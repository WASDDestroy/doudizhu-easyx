/* ============================================================================
 *  client.cpp —— 客户端库：内部一个收包线程 + 事件队列 + 本地镜像 + v2 资源引擎
 *
 *  对外的承诺（docs/interface_conventions.md）：
 *    - 所有事件由主线程 poll 取，绝不跨线程回调
 *    - 手牌只能通过 EV_HAND 整份覆盖，客户端不需要自己删牌
 *    - 纯 C 风格面向过程实现（无 OOP / STL / 现代 C++）
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_client.h"

#include "tcp.h"
#include "avatar_codec.h"
#include "messages.h"
#include "sha256.h"
#include "res_store.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EV_QUEUE_MAX         256
#define RES_QUEUE_MAX        (DDZ_RES_MAX_ITEMS + 32)
#define RES_READY_MAX        (DDZ_RES_MAX_ITEMS + 32)
#define RES_WARNING_MAX      DDZ_RES_MAX_ITEMS
#define RES_WARNING_TEXT_CAP 128
#define RES_PUT_RAW_CHUNK    2700  /* 2700 raw bytes -> 3600 Base64 chars */

typedef struct {
    char     key[DDZ_RES_KEY_LEN];
    char     type[DDZ_RES_TYPE_LEN];
    int      scope;                         /* DDZ_RES_SCOPE_THEME / DYNAMIC */
    uint64_t size;
    char     sha256[DDZ_RES_SHA256_HEX_LEN + 1];
} ClientResItem;

typedef struct {
    char key[DDZ_RES_KEY_LEN];
    char path[DDZ_RES_PATH_MAX];
} ClientReadyRes;

struct DdzClient {
    NetConn*            conn;
    HANDLE              th;
    volatile LONG       alive;
    volatile LONG       connecting;
    int                 async_connect;
    char                connect_host[128];
    int                 connect_port;
    char                connect_nick[DDZ_NICK_LEN];
    int                 connect_timeout_ms;
    DWORD               connect_start_tick;
    DWORD               join_sent_tick;

    CRITICAL_SECTION    mu;
    CRITICAL_SECTION    send_mu;
    DdzEvent            q[EV_QUEUE_MAX];
    int                 q_head;
    int                 q_count;
    char                err[256];

    /* 跨重连保留的本地配置与身份 */
    char                cache_dir[DDZ_RES_PATH_MAX];
    char                local_user_id[DDZ_USER_ID_LEN];
    unsigned char*      local_avatar_raw;
    int                 local_avatar_raw_len;
    int                 local_avatar_is_custom;

    /* 本地镜像 */
    int  my_seat;
    int  phase;
    int  turn;
    int  landlord;
    int  base;
    int  mult;
    int  counts[DDZ_NUM_SEATS];
    int  hand[DDZ_MAX_HAND];
    int  hand_n;
    int  connected;
    char nick[DDZ_NUM_SEATS][DDZ_NICK_LEN];
    char seat_user_id[DDZ_NUM_SEATS][DDZ_USER_ID_LEN];

    /* 座位头像镜像（由动态资源通道更新） */
    char*          seat_avatar_b64[DDZ_NUM_SEATS];
    int            seat_avatar_b64_len[DDZ_NUM_SEATS];
    unsigned char* seat_avatar_bmp[DDZ_NUM_SEATS];
    int            seat_avatar_bmp_len[DDZ_NUM_SEATS];
    int            seat_avatar_is_custom[DDZ_NUM_SEATS];
    char           pending_own_avatar_sha256[DDZ_RES_SHA256_HEX_LEN + 1];
    char           pending_own_profile_sha256[DDZ_RES_SHA256_HEX_LEN + 1];

    /* 房间生效短消息目录 */
    DdzMessageCatalog msg_catalog;

    /* 协议 v2 资源下载阶段与动态资源下载状态 */
    int            res_policy;
    int            res_policy_received;
    int            res_manifest_ended;
    int            res_prejoin_done;
    int            res_ack_status;
    char           res_manifest_sha256[DDZ_RES_SHA256_HEX_LEN + 1];
    uint64_t       res_completed_bytes;
    int            res_theme_failed;
    DWORD          res_last_rx_tick;

    DdzResProgress progress;

    ClientResItem  manifest_items[RES_QUEUE_MAX];
    int            manifest_count;
    ClientResItem  post_manifest_dyn[RES_QUEUE_MAX];
    int            post_manifest_dyn_count;
    ClientResItem  dl_queue[RES_QUEUE_MAX];
    int            dl_queue_count;

    ClientReadyRes ready_res[RES_READY_MAX];
    int            ready_res_count;

    char           res_warnings[RES_WARNING_MAX][RES_WARNING_TEXT_CAP];
    int            res_warning_count;

    /* 当前单资源下载上下文（仅收包线程访问） */
    int            rx_active;
    int            rx_began;
    ClientResItem  rx_item;
    unsigned char* rx_buf;
    size_t         rx_cap;
    size_t         rx_received;
    uint64_t       rx_expected_size;
    int            rx_retry_count;
    DWORD          rx_start_tick;
    DWORD          rx_last_emit_tick;
    size_t         rx_last_emit_bytes;
};

/* --------------------------------------------------------------- 基础工具 */

static char* next_tok(char** p)
{
    char* s = *p;
    char* start;

    while (*s == ' ' || *s == '\t') ++s;
    if (!*s) { *p = s; return NULL; }

    start = s;
    while (*s && *s != ' ' && *s != '\t') ++s;
    if (*s) { *s = '\0'; ++s; }
    *p = s;
    return start;
}

static int toi(const char* s, int def)
{
    char* end = NULL;
    long v;
    if (!s || !*s) return def;
    v = strtol(s, &end, 10);
    if (!end || *end != '\0') return def;
    return (int)v;
}

static uint64_t tou64(const char* s, uint64_t def)
{
    char* end = NULL;
    unsigned long long v;
    if (!s || !*s || s[0] == '-') return def;
    v = strtoull(s, &end, 10);
    if (!end || *end != '\0') return def;
    return (uint64_t)v;
}

static int utf8_to_wide_local(const char* s, wchar_t* out, int cap)
{
    int n;
    if (!s || !out || cap <= 0) return 0;
    n = MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap);
    if (n <= 0 || n > cap) {
        out[0] = L'\0';
        return 0;
    }
    return n - 1;
}

static int read_file_utf8_bounded(const char* path, size_t max_bytes,
                                  unsigned char** out_buf, size_t* out_len)
{
    wchar_t wpath[1024];
    WIN32_FILE_ATTRIBUTE_DATA fad;
    uint64_t fsize;
    FILE* fp;
    unsigned char* buf;
    size_t nread;

    if (!path || !*path || !out_buf || !out_len) return -1;
    *out_buf = NULL;
    *out_len = 0;

    if (!utf8_to_wide_local(path, wpath, 1024)) return -1;
    if (!GetFileAttributesExW(wpath, GetFileExInfoStandard, &fad)) return -1;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return -1;
    fsize = (((uint64_t)fad.nFileSizeHigh) << 32) | (uint64_t)fad.nFileSizeLow;
    if (fsize == 0u || fsize > (uint64_t)max_bytes) return -1;

    fp = _wfopen(wpath, L"rb");
    if (!fp) return -1;

    buf = (unsigned char*)malloc((size_t)fsize + 1u);
    if (!buf) {
        fclose(fp);
        return -1;
    }
    nread = fread(buf, 1u, (size_t)fsize, fp);
    fclose(fp);
    if (nread != (size_t)fsize) {
        free(buf);
        return -1;
    }
    buf[nread] = '\0';
    *out_buf = buf;
    *out_len = nread;
    return 0;
}

/* 解析 seat.<0..2>.avatar (kind=1) 或 seat.<0..2>.profile (kind=2) */
static int parse_seat_res_key(const char* key, int* out_seat, int* out_kind)
{
    int seat;
    if (!key) return 0;
    if (strncmp(key, "seat.", 5) != 0) return 0;
    if (key[5] < '0' || key[5] > '2') return 0;
    seat = key[5] - '0';
    if (strcmp(key + 6, ".avatar") == 0) {
        if (out_seat) *out_seat = seat;
        if (out_kind) *out_kind = 1;
        return 1;
    }
    if (strcmp(key + 6, ".profile") == 0) {
        if (out_seat) *out_seat = seat;
        if (out_kind) *out_kind = 2;
        return 1;
    }
    return 0;
}

/* 必须在持有 c->mu 锁时调用 */
static void enqueue_event_locked(DdzClient* c, const DdzEvent* e)
{
    int tail;
    if (c->q_count >= EV_QUEUE_MAX) {
        c->q_head = (c->q_head + 1) % EV_QUEUE_MAX;
        c->q_count--;
    }
    tail = (c->q_head + c->q_count) % EV_QUEUE_MAX;
    c->q[tail] = *e;
    c->q_count++;
}

/* 必须在持有 c->mu 锁时调用 */
static void emit_res_progress_locked(DdzClient* c)
{
    DdzEvent e;
    memset(&e, 0, sizeof(e));
    e.type = DDZ_EV_RES_PROGRESS;
    e.seat = -1;
    e.value = c->progress.stage;
    enqueue_event_locked(c, &e);
}

/* 必须在持有 c->mu 锁时调用 */
static void clear_seat_avatar_locked(DdzClient* c, int seat)
{
    if (!c || seat < 0 || seat >= DDZ_NUM_SEATS) return;
    free(c->seat_avatar_b64[seat]);
    c->seat_avatar_b64[seat] = NULL;
    c->seat_avatar_b64_len[seat] = 0;
    free(c->seat_avatar_bmp[seat]);
    c->seat_avatar_bmp[seat] = NULL;
    c->seat_avatar_bmp_len[seat] = 0;
    c->seat_avatar_is_custom[seat] = 0;
}

/* 必须在持有 c->mu 锁时调用 */
static void set_ready_res_locked(DdzClient* c, const char* key, const char* path)
{
    int i;
    if (!c || !key || !*key || !path || !*path) return;
    for (i = 0; i < c->ready_res_count; ++i) {
        if (strcmp(c->ready_res[i].key, key) == 0) {
            snprintf(c->ready_res[i].path, sizeof(c->ready_res[i].path), "%s", path);
            return;
        }
    }
    if (c->ready_res_count < RES_READY_MAX) {
        ClientReadyRes* r = &c->ready_res[c->ready_res_count++];
        snprintf(r->key, sizeof(r->key), "%s", key);
        snprintf(r->path, sizeof(r->path), "%s", path);
    }
}

/* 必须在持有 c->mu 锁时调用 */
static void remove_ready_res_locked(DdzClient* c, const char* key)
{
    int i;
    if (!c || !key || !*key) return;
    for (i = 0; i < c->ready_res_count; ++i) {
        if (strcmp(c->ready_res[i].key, key) == 0) {
            if (i + 1 < c->ready_res_count) {
                memmove(&c->ready_res[i], &c->ready_res[i + 1],
                        (size_t)(c->ready_res_count - i - 1) * sizeof(ClientReadyRes));
            }
            c->ready_res_count--;
            return;
        }
    }
}

/* 必须在持有 c->mu 锁时调用 */
static const char* find_ready_res_locked(const DdzClient* c, const char* key)
{
    int i;
    if (!c || !key || !*key) return NULL;
    for (i = 0; i < c->ready_res_count; ++i) {
        if (strcmp(c->ready_res[i].key, key) == 0) {
            return c->ready_res[i].path;
        }
    }
    return NULL;
}

/* 必须在持有 c->mu 锁时调用 */
static int set_local_avatar_default_locked(DdzClient* c)
{
    unsigned char* copy;
    if (!c) return -1;
    copy = (unsigned char*)malloc((size_t)DDZ_AVATAR_NONE_MAGIC_LEN);
    if (!copy) return -1;
    memcpy(copy, DDZ_AVATAR_NONE_MAGIC, (size_t)DDZ_AVATAR_NONE_MAGIC_LEN);
    free(c->local_avatar_raw);
    c->local_avatar_raw = copy;
    c->local_avatar_raw_len = DDZ_AVATAR_NONE_MAGIC_LEN;
    c->local_avatar_is_custom = 0;
    return 0;
}

/* --------------------------------------------------------------- 发送封装 */

static int send_line_raw(DdzClient* c, const char* line)
{
    NetConn* conn;
    int rc;

    if (!c || !line) return -1;
    EnterCriticalSection(&c->mu);
    conn = c->conn;
    LeaveCriticalSection(&c->mu);
    if (!conn) return -1;

    EnterCriticalSection(&c->send_mu);
    rc = net_send_line(conn, line);
    LeaveCriticalSection(&c->send_mu);
    return (rc == 0) ? 0 : -1;
}

static int send_cmd(DdzClient* c, const char* fmt, ...)
{
    char buf[DDZ_LINE_MAX];
    va_list ap;

    if (!c) return -1;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = '\0';

    if (send_line_raw(c, buf) != 0) {
        EnterCriticalSection(&c->mu);
        snprintf(c->err, sizeof(c->err), "send failed");
        LeaveCriticalSection(&c->mu);
        return -1;
    }
    return 0;
}

static int send_res_put(DdzClient* c, const char* key,
                        const unsigned char* raw, int raw_len)
{
    NetConn* conn;
    char hdr[DDZ_LINE_MAX];
    char line[DDZ_RES_LINE_MAX + 1];
    char b64[DDZ_RES_CHUNK_B64_LEN + 8];
    char sha_hex[DDZ_RES_SHA256_HEX_LEN + 1];
    int off = 0;
    int rc = 0;

    if (!c || !key || !*key) return -1;
    EnterCriticalSection(&c->mu);
    conn = c->conn;
    LeaveCriticalSection(&c->mu);
    if (!conn) return -1;

    EnterCriticalSection(&c->send_mu);
    if (!raw || raw_len <= 0) {
        snprintf(hdr, sizeof(hdr), "RES_PUT_BEGIN %s 0 -", key);
        if (net_send_line(conn, hdr) != 0 ||
            net_send_line(conn, "RES_PUT_END") != 0) {
            rc = -1;
        }
    } else {
        ddz_sha256_bytes_hex(raw, (size_t)raw_len, sha_hex);
        snprintf(hdr, sizeof(hdr), "RES_PUT_BEGIN %s %d %s", key, raw_len, sha_hex);
        if (net_send_line(conn, hdr) != 0) {
            rc = -1;
        } else {
            while (off < raw_len) {
                int chunk = raw_len - off;
                int enc_len;
                if (chunk > RES_PUT_RAW_CHUNK) chunk = RES_PUT_RAW_CHUNK;
                enc_len = ddz_b64_encode(raw + off, chunk, b64, (int)sizeof(b64));
                if (enc_len <= 0) {
                    rc = -1;
                    break;
                }
                snprintf(line, sizeof(line), "RES_PUT_DATA %s", b64);
                if (net_send_line(conn, line) != 0) {
                    rc = -1;
                    break;
                }
                off += chunk;
            }
            if (rc == 0 && net_send_line(conn, "RES_PUT_END") != 0) {
                rc = -1;
            }
        }
    }
    LeaveCriticalSection(&c->send_mu);
    return rc;
}

static void fail_and_disconnect(DdzClient* c, const char* msg)
{
    DdzEvent e;
    const char* err_txt = (msg && *msg) ? msg : "connect failed";

    memset(&e, 0, sizeof(e));
    e.type = DDZ_EV_DISCONNECTED;
    e.seat = -1;
    snprintf(e.text, sizeof(e.text), "%s", err_txt);

    EnterCriticalSection(&c->mu);
    snprintf(c->err, sizeof(c->err), "%s", err_txt);
    c->connected = 0;
    enqueue_event_locked(c, &e);
    LeaveCriticalSection(&c->mu);

    InterlockedExchange(&c->connecting, 0);
    InterlockedExchange(&c->alive, 0);
}

/* ----------------------------------------------------- 资源下载与应用引擎 */

static void clear_rx_state(DdzClient* c)
{
    free(c->rx_buf);
    c->rx_buf = NULL;
    c->rx_cap = 0;
    c->rx_received = 0;
    c->rx_expected_size = 0;
    c->rx_began = 0;
}

static void cancel_queued_res(DdzClient* c, const char* key)
{
    int i;
    if (!c || !key || !*key) return;
    for (i = 0; i < c->dl_queue_count; ) {
        if (strcmp(c->dl_queue[i].key, key) == 0) {
            if (i + 1 < c->dl_queue_count) {
                memmove(&c->dl_queue[i], &c->dl_queue[i + 1],
                        (size_t)(c->dl_queue_count - i - 1) * sizeof(ClientResItem));
            }
            c->dl_queue_count--;
        } else {
            ++i;
        }
    }
    if (c->rx_active && strcmp(c->rx_item.key, key) == 0) {
        clear_rx_state(c);
        c->rx_active = 0;
        c->rx_retry_count = 0;
    }
}

static void enqueue_dl_item(DdzClient* c, const ClientResItem* item)
{
    int i;
    if (!c || !item || !item->key[0]) return;
    /* 若同 key 已在队列中，直接刷新元数据，避免重复拉取旧版本 */
    for (i = 0; i < c->dl_queue_count; ++i) {
        if (strcmp(c->dl_queue[i].key, item->key) == 0) {
            c->dl_queue[i] = *item;
            return;
        }
    }
    if (c->dl_queue_count < RES_QUEUE_MAX) {
        c->dl_queue[c->dl_queue_count++] = *item;
    }
}

static void apply_dynamic_bytes(DdzClient* c, const char* key,
                                const unsigned char* raw, size_t raw_len)
{
    int seat = -1;
    int kind = 0;

    if (!c || !key || !raw || raw_len == 0u) return;
    if (!parse_seat_res_key(key, &seat, &kind)) return;

    if (kind == 1) {
        int is_custom = 0;
        int accepted = 0;
        int b64_len;
        char* b64_buf;
        unsigned char* bmp_copy = NULL;

        if (raw_len > (size_t)DDZ_AVATAR_MAX_RAW_BYTES) return;
        if (ddz_avatar_is_magic_raw(raw, (int)raw_len)) {
            accepted = 1;
            is_custom = 0;
        } else if (ddz_avatar_validate_bmp(raw, (int)raw_len, NULL, NULL, NULL)) {
            accepted = 1;
            is_custom = 1;
        }
        if (!accepted) return;

        b64_len = ddz_b64_encoded_len((int)raw_len);
        if (b64_len <= 0 || b64_len > DDZ_AVATAR_MAX_B64_LEN) return;
        b64_buf = (char*)malloc((size_t)b64_len + 1u);
        if (!b64_buf) return;
        if (ddz_b64_encode(raw, (int)raw_len, b64_buf, b64_len + 1) != b64_len) {
            free(b64_buf);
            return;
        }

        if (is_custom) {
            bmp_copy = (unsigned char*)malloc(raw_len);
            if (!bmp_copy) {
                free(b64_buf);
                return;
            }
            memcpy(bmp_copy, raw, raw_len);
        }

        EnterCriticalSection(&c->mu);
        clear_seat_avatar_locked(c, seat);
        c->seat_avatar_b64[seat] = b64_buf;
        c->seat_avatar_b64_len[seat] = b64_len;
        if (is_custom) {
            c->seat_avatar_bmp[seat] = bmp_copy;
            c->seat_avatar_bmp_len[seat] = (int)raw_len;
            c->seat_avatar_is_custom[seat] = 1;
        } else {
            c->seat_avatar_is_custom[seat] = 0;
        }
        {
            DdzEvent ev;
            memset(&ev, 0, sizeof(ev));
            ev.type = DDZ_EV_AVATAR;
            ev.seat = seat;
            ev.value = is_custom;
            enqueue_event_locked(c, &ev);
        }
        LeaveCriticalSection(&c->mu);
    } else if (kind == 2) {
        char uid_buf[DDZ_USER_ID_LEN];
        char nick_buf[DDZ_NICK_LEN];

        if (raw_len > 4096u) return;
        if (ddz_profile_parse((const char*)raw, (int)raw_len,
                              uid_buf, (int)sizeof(uid_buf),
                              nick_buf, (int)sizeof(nick_buf)) != 0) {
            return;
        }

        EnterCriticalSection(&c->mu);
        snprintf(c->seat_user_id[seat], DDZ_USER_ID_LEN, "%s", uid_buf);
        if (nick_buf[0] != '\0') {
            snprintf(c->nick[seat], DDZ_NICK_LEN, "%s", nick_buf);
        }
        {
            DdzEvent ev;
            memset(&ev, 0, sizeof(ev));
            ev.type = DDZ_EV_PROFILE;
            ev.seat = seat;
            snprintf(ev.text, sizeof(ev.text), "%s", uid_buf);
            enqueue_event_locked(c, &ev);
        }
        LeaveCriticalSection(&c->mu);
    }
}

static void apply_dynamic_from_cache(DdzClient* c, const char* key, const char* path)
{
    unsigned char* raw = NULL;
    size_t raw_len = 0;
    if (!c || !key || !path || !*path) return;
    if (read_file_utf8_bounded(path, (size_t)DDZ_RES_MAX_FILE_BYTES, &raw, &raw_len) != 0) {
        return;
    }
    apply_dynamic_bytes(c, key, raw, raw_len);
    free(raw);
}

static void record_warning(DdzClient* c, const char* key, const char* reason, int is_theme)
{
    char warn[RES_WARNING_TEXT_CAP];
    DdzEvent ev;

    snprintf(warn, sizeof(warn), "%s: %s",
             (key && *key) ? key : "resource",
             (reason && *reason) ? reason : "failed");

    EnterCriticalSection(&c->mu);
    if (c->res_warning_count < RES_WARNING_MAX) {
        snprintf(c->res_warnings[c->res_warning_count], RES_WARNING_TEXT_CAP, "%s", warn);
        c->res_warning_count++;
    }
    snprintf(c->progress.warning_text, sizeof(c->progress.warning_text), "%s", warn);
    if (is_theme) {
        c->progress.failed_items++;
        c->res_theme_failed++;
    }
    memset(&ev, 0, sizeof(ev));
    ev.type = DDZ_EV_RES_WARNING;
    ev.seat = -1;
    ev.value = c->res_warning_count;
    snprintf(ev.text, sizeof(ev.text), "%s", warn);
    enqueue_event_locked(c, &ev);
    LeaveCriticalSection(&c->mu);
}

static void pump_res_queue(DdzClient* c);

static void finish_prejoin(DdzClient* c)
{
    char msg_path[DDZ_RES_PATH_MAX];
    char ack_line[DDZ_LINE_MAX];
    char join_line[DDZ_LINE_MAX];
    char manifest_sha[DDZ_RES_SHA256_HEX_LEN + 1];
    char nick_copy[DDZ_NICK_LEN];
    int policy;
    int ack_status;
    int i;

    msg_path[0] = '\0';
    EnterCriticalSection(&c->mu);
    if (c->res_prejoin_done) {
        LeaveCriticalSection(&c->mu);
        return;
    }
    {
        const char* p = find_ready_res_locked(c, "messages");
        if (!p) p = find_ready_res_locked(c, "text.messages");
        if (p) snprintf(msg_path, sizeof(msg_path), "%s", p);
    }
    policy = c->res_policy;
    if (policy == DDZ_RES_POLICY_NONE) {
        ack_status = DDZ_RES_ACK_SKIP;
    } else if (c->res_theme_failed > 0) {
        ack_status = DDZ_RES_ACK_PARTIAL;
    } else {
        ack_status = DDZ_RES_ACK_OK;
    }
    snprintf(manifest_sha, sizeof(manifest_sha), "%s",
             c->res_manifest_sha256[0] ? c->res_manifest_sha256 : "-");
    snprintf(nick_copy, sizeof(nick_copy), "%s",
             c->connect_nick[0] ? c->connect_nick : "player");
    LeaveCriticalSection(&c->mu);

    /* 若下载或缓存命中了 messages.txt，重载当前房间短消息目录 */
    if (msg_path[0] != '\0') {
        unsigned char* raw = NULL;
        size_t raw_len = 0;
        if (read_file_utf8_bounded(msg_path, 256u * 1024u, &raw, &raw_len) == 0) {
            DdzMessageCatalog parsed;
            if (ddz_msg_catalog_load_text(&parsed, (const char*)raw, (int)raw_len) == 0) {
                EnterCriticalSection(&c->mu);
                c->msg_catalog = parsed;
                LeaveCriticalSection(&c->mu);
            } else {
                record_warning(c, "messages", "invalid messages catalog", 0);
            }
            free(raw);
        }
    }

    EnterCriticalSection(&c->mu);
    c->res_prejoin_done = 1;
    c->res_ack_status = ack_status;
    c->progress.stage = DDZ_RES_STAGE_DONE;
    c->progress.cur_key[0] = '\0';
    c->progress.cur_item_bytes = 0u;
    c->progress.cur_item_done = 0u;
    c->progress.retry_count = 0;
    emit_res_progress_locked(c);
    {
        DdzEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = DDZ_EV_RES_READY;
        ev.seat = -1;
        ev.value = policy;
        ev.scope = ack_status;
        enqueue_event_locked(c, &ev);
    }
    LeaveCriticalSection(&c->mu);

    snprintf(ack_line, sizeof(ack_line), "RES_ACK %s %s",
             manifest_sha, ddz_res_ack_to_str(ack_status));
    if (send_line_raw(c, ack_line) != 0) {
        fail_and_disconnect(c, "send RES_ACK failed");
        return;
    }

    c->join_sent_tick = GetTickCount();
    snprintf(join_line, sizeof(join_line), "JOIN %s", nick_copy);
    if (send_line_raw(c, join_line) != 0) {
        fail_and_disconnect(c, "send JOIN failed");
        return;
    }

    /* 若清单中附带了 DYNAMIC 条目，入座后再按需拉取 */
    if (c->post_manifest_dyn_count > 0) {
        for (i = 0; i < c->post_manifest_dyn_count; ++i) {
            enqueue_dl_item(c, &c->post_manifest_dyn[i]);
        }
        c->post_manifest_dyn_count = 0;
        pump_res_queue(c);
    }
}

static void pump_res_queue(DdzClient* c)
{
    char cache_dir[DDZ_RES_PATH_MAX];

    if (!c) return;
    EnterCriticalSection(&c->mu);
    snprintf(cache_dir, sizeof(cache_dir), "%s", c->cache_dir);
    LeaveCriticalSection(&c->mu);

    while (!c->rx_active && c->dl_queue_count > 0) {
        ClientResItem item = c->dl_queue[0];
        char cached_path[DDZ_RES_PATH_MAX];

        if (c->dl_queue_count > 1) {
            memmove(&c->dl_queue[0], &c->dl_queue[1],
                    (size_t)(c->dl_queue_count - 1) * sizeof(ClientResItem));
        }
        c->dl_queue_count--;

        if (ddz_res_cache_lookup_verified(cache_dir, item.sha256, item.type,
                                          item.size, cached_path,
                                          (int)sizeof(cached_path)) == 1) {
            EnterCriticalSection(&c->mu);
            if (item.scope == DDZ_RES_SCOPE_THEME) {
                set_ready_res_locked(c, item.key, cached_path);
            }
            if (item.scope == DDZ_RES_SCOPE_THEME && !c->res_prejoin_done) {
                c->res_completed_bytes += item.size;
                c->progress.stage = DDZ_RES_STAGE_DOWNLOADING;
                snprintf(c->progress.cur_key, sizeof(c->progress.cur_key), "%s", item.key);
                c->progress.cur_item_bytes = item.size;
                c->progress.cur_item_done = item.size;
                c->progress.done_items++;
                c->progress.done_bytes = c->res_completed_bytes;
                c->progress.retry_count = 0;
                emit_res_progress_locked(c);
            }
            LeaveCriticalSection(&c->mu);

            if (item.scope == DDZ_RES_SCOPE_DYNAMIC) {
                apply_dynamic_from_cache(c, item.key, cached_path);
            }
            continue;
        }

        /* 缓存未命中：发起单资源拉取 RES_GET <key> */
        {
            char get_line[DDZ_LINE_MAX];
            DWORD now = GetTickCount();

            clear_rx_state(c);
            c->rx_active = 1;
            c->rx_began = 0;
            c->rx_item = item;
            c->rx_expected_size = item.size;
            c->rx_retry_count = 0;
            c->rx_start_tick = now;
            c->rx_last_emit_tick = now;
            c->rx_last_emit_bytes = 0;
            c->res_last_rx_tick = now;

            if (item.scope == DDZ_RES_SCOPE_THEME && !c->res_prejoin_done) {
                EnterCriticalSection(&c->mu);
                c->progress.stage = DDZ_RES_STAGE_DOWNLOADING;
                snprintf(c->progress.cur_key, sizeof(c->progress.cur_key), "%s", item.key);
                c->progress.cur_item_bytes = item.size;
                c->progress.cur_item_done = 0u;
                c->progress.done_bytes = c->res_completed_bytes;
                c->progress.retry_count = 0;
                emit_res_progress_locked(c);
                LeaveCriticalSection(&c->mu);
            }

            snprintf(get_line, sizeof(get_line), "RES_GET %s", item.key);
            if (send_line_raw(c, get_line) != 0) {
                clear_rx_state(c);
                c->rx_active = 0;
                fail_and_disconnect(c, "send RES_GET failed");
                return;
            }
            break;
        }
    }

    if (!c->rx_active && c->dl_queue_count == 0 &&
        c->res_manifest_ended && !c->res_prejoin_done) {
        finish_prejoin(c);
    }
}

static void handle_rx_failure(DdzClient* c, const char* reason)
{
    ClientResItem failed_item;
    int is_theme;
    int policy;

    if (!c || !c->rx_active) return;

    clear_rx_state(c);
    c->rx_retry_count++;

    if (c->rx_retry_count <= DDZ_RES_MAX_RETRIES) {
        char get_line[DDZ_LINE_MAX];
        DWORD now = GetTickCount();
        c->res_last_rx_tick = now;
        c->rx_start_tick = now;
        c->rx_last_emit_tick = now;
        c->rx_last_emit_bytes = 0;

        if (c->rx_item.scope == DDZ_RES_SCOPE_THEME && !c->res_prejoin_done) {
            EnterCriticalSection(&c->mu);
            c->progress.stage = DDZ_RES_STAGE_DOWNLOADING;
            snprintf(c->progress.cur_key, sizeof(c->progress.cur_key), "%s", c->rx_item.key);
            c->progress.cur_item_done = 0u;
            c->progress.done_bytes = c->res_completed_bytes;
            c->progress.retry_count = c->rx_retry_count;
            emit_res_progress_locked(c);
            LeaveCriticalSection(&c->mu);
        }

        snprintf(get_line, sizeof(get_line), "RES_GET %s", c->rx_item.key);
        if (send_line_raw(c, get_line) != 0) {
            c->rx_active = 0;
            fail_and_disconnect(c, "send RES_GET failed");
        }
        return;
    }

    /* 重试耗尽 */
    failed_item = c->rx_item;
    c->rx_active = 0;
    c->rx_retry_count = 0;
    is_theme = (failed_item.scope == DDZ_RES_SCOPE_THEME) ? 1 : 0;

    EnterCriticalSection(&c->mu);
    policy = c->res_policy;
    LeaveCriticalSection(&c->mu);

    if (policy == DDZ_RES_POLICY_REQUIRED && is_theme && !c->res_prejoin_done) {
        EnterCriticalSection(&c->mu);
        c->progress.stage = DDZ_RES_STAGE_FAILED;
        c->progress.failed_items++;
        c->res_theme_failed++;
        snprintf(c->progress.warning_text, sizeof(c->progress.warning_text),
                 "%s: %s", failed_item.key, (reason && *reason) ? reason : "failed");
        emit_res_progress_locked(c);
        LeaveCriticalSection(&c->mu);

        fail_and_disconnect(c, "resource verification failed");
        return;
    }

    record_warning(c, failed_item.key, reason, (is_theme && !c->res_prejoin_done) ? 1 : 0);
    pump_res_queue(c);
}

/* --------------------------------------------------------------- 协议行解析 */

static void on_line(DdzClient* c, char* line)
{
    DdzEvent e;
    char* p = line;
    char* cmd;
    int need_upload_own_dynamic = 0;
    int uploaded_seat = -1;

    memset(&e, 0, sizeof(e));
    e.seat = -1;
    e.type = DDZ_EV_NONE;

    cmd = next_tok(&p);
    if (!cmd) return;

    /* -------------------- 资源协议指令（Pre-JOIN / Post-JOIN） -------------------- */

    if (strcmp(cmd, "RES_POLICY") == 0) {
        char* pol_tok = next_tok(&p);
        char* sha_tok = next_tok(&p);
        char* cnt_tok = next_tok(&p);
        char* bytes_tok = next_tok(&p);
        int pol = DDZ_RES_POLICY_NONE;
        int item_cnt;
        uint64_t total_bytes;

        if (!pol_tok || ddz_res_policy_from_str(pol_tok, &pol) != 0) {
            fail_and_disconnect(c, "invalid RES_POLICY");
            return;
        }
        item_cnt = toi(cnt_tok, 0);
        if (item_cnt < 0) item_cnt = 0;
        total_bytes = tou64(bytes_tok, 0u);

        EnterCriticalSection(&c->mu);
        c->res_policy = pol;
        c->res_policy_received = 1;
        c->res_manifest_ended = 0;
        c->manifest_count = 0;
        c->post_manifest_dyn_count = 0;
        snprintf(c->res_manifest_sha256, sizeof(c->res_manifest_sha256), "%s",
                 (sha_tok && *sha_tok) ? sha_tok : "-");
        c->progress.policy = pol;
        c->progress.stage = DDZ_RES_STAGE_MANIFEST;
        c->progress.total_items = item_cnt;
        c->progress.done_items = 0;
        c->progress.failed_items = 0;
        c->progress.total_bytes = total_bytes;
        c->progress.done_bytes = 0u;
        c->progress.cur_item_bytes = 0u;
        c->progress.cur_item_done = 0u;
        c->progress.retry_count = 0;
        c->progress.speed_bps = 0u;
        c->progress.cur_key[0] = '\0';
        c->res_completed_bytes = 0u;
        c->res_theme_failed = 0;
        emit_res_progress_locked(c);
        LeaveCriticalSection(&c->mu);
        return;
    }

    if (strcmp(cmd, "RES_ITEM") == 0) {
        char* key_tok = next_tok(&p);
        char* type_tok = next_tok(&p);
        char* scope_tok = next_tok(&p);
        char* size_tok = next_tok(&p);
        char* sha_tok = next_tok(&p);
        int scope = DDZ_RES_SCOPE_THEME;
        uint64_t fsize;

        if (!key_tok || !type_tok || !scope_tok || !size_tok || !sha_tok) return;
        if (!ddz_res_key_is_valid(key_tok) || !ddz_res_type_is_valid(type_tok)) return;
        if (ddz_res_scope_from_str(scope_tok, &scope) != 0) return;
        fsize = tou64(size_tok, 0u);
        if (fsize == 0u || fsize > (uint64_t)DDZ_RES_MAX_FILE_BYTES) return;
        if (!ddz_sha256_is_valid_hex(sha_tok)) return;

        if (c->manifest_count < RES_QUEUE_MAX) {
            ClientResItem* it = &c->manifest_items[c->manifest_count++];
            memset(it, 0, sizeof(*it));
            snprintf(it->key, sizeof(it->key), "%s", key_tok);
            snprintf(it->type, sizeof(it->type), "%s", type_tok);
            it->scope = scope;
            it->size = fsize;
            snprintf(it->sha256, sizeof(it->sha256), "%s", sha_tok);
        }
        return;
    }

    if (strcmp(cmd, "RES_MANIFEST_END") == 0) {
        int policy;
        int i;
        int theme_cnt = 0;
        uint64_t theme_bytes = 0u;

        EnterCriticalSection(&c->mu);
        c->res_manifest_ended = 1;
        policy = c->res_policy;
        LeaveCriticalSection(&c->mu);

        if (policy == DDZ_RES_POLICY_NONE) {
            EnterCriticalSection(&c->mu);
            c->progress.total_items = 0;
            c->progress.total_bytes = 0u;
            LeaveCriticalSection(&c->mu);
            finish_prejoin(c);
            return;
        }

        for (i = 0; i < c->manifest_count; ++i) {
            if (c->manifest_items[i].scope == DDZ_RES_SCOPE_THEME) {
                enqueue_dl_item(c, &c->manifest_items[i]);
                theme_cnt++;
                theme_bytes += c->manifest_items[i].size;
            } else {
                if (c->post_manifest_dyn_count < RES_QUEUE_MAX) {
                    c->post_manifest_dyn[c->post_manifest_dyn_count++] = c->manifest_items[i];
                }
            }
        }

        EnterCriticalSection(&c->mu);
        c->progress.total_items = theme_cnt;
        c->progress.total_bytes = theme_bytes;
        LeaveCriticalSection(&c->mu);

        pump_res_queue(c);
        return;
    }

    if (strcmp(cmd, "RES_BEGIN") == 0) {
        char* key_tok = next_tok(&p);
        char* size_tok = next_tok(&p);
        char* sha_tok = next_tok(&p);
        uint64_t fsize;

        if (!c->rx_active) return;
        if (!key_tok || strcmp(key_tok, c->rx_item.key) != 0) return;

        fsize = tou64(size_tok, 0u);
        if (fsize == 0u || fsize > (uint64_t)DDZ_RES_MAX_FILE_BYTES ||
            !sha_tok || !ddz_sha256_is_valid_hex(sha_tok)) {
            handle_rx_failure(c, "invalid RES_BEGIN header");
            return;
        }
        if (c->rx_item.scope == DDZ_RES_SCOPE_DYNAMIC) {
            /* 动态资源可能在 RES_NOTIFY 与 RES_GET 之间已被更新，采纳服务端权威大小与哈希 */
            c->rx_item.size = fsize;
            snprintf(c->rx_item.sha256, sizeof(c->rx_item.sha256), "%s", sha_tok);
        } else {
            if (c->rx_item.size > 0u && fsize != c->rx_item.size) {
                handle_rx_failure(c, "RES_BEGIN size mismatch");
                return;
            }
            if (c->rx_item.sha256[0] != '\0' && strcmp(c->rx_item.sha256, "-") != 0 &&
                strcmp(sha_tok, c->rx_item.sha256) != 0) {
                handle_rx_failure(c, "RES_BEGIN sha256 mismatch");
                return;
            }
        }

        clear_rx_state(c);
        c->rx_buf = (unsigned char*)malloc((size_t)fsize);
        if (!c->rx_buf) {
            handle_rx_failure(c, "out of memory");
            return;
        }
        c->rx_cap = (size_t)fsize;
        c->rx_expected_size = fsize;
        c->rx_received = 0u;
        c->rx_began = 1;
        c->rx_start_tick = GetTickCount();
        c->rx_last_emit_tick = c->rx_start_tick;
        c->rx_last_emit_bytes = 0u;

        if (c->rx_item.scope == DDZ_RES_SCOPE_THEME && !c->res_prejoin_done) {
            EnterCriticalSection(&c->mu);
            c->progress.stage = DDZ_RES_STAGE_DOWNLOADING;
            c->progress.cur_item_bytes = fsize;
            c->progress.cur_item_done = 0u;
            emit_res_progress_locked(c);
            LeaveCriticalSection(&c->mu);
        }
        return;
    }

    if (strcmp(cmd, "RES_DATA") == 0) {
        char* key_tok = next_tok(&p);
        char* chunk_tok = next_tok(&p);
        unsigned char dec[DDZ_RES_LINE_MAX];
        int clen;
        int dec_len;
        DWORD now;

        if (!c->rx_active || !c->rx_began) return;
        if (!key_tok || strcmp(key_tok, c->rx_item.key) != 0) return;
        if (!chunk_tok || !*chunk_tok) {
            handle_rx_failure(c, "empty RES_DATA chunk");
            return;
        }
        clen = (int)strlen(chunk_tok);
        if (clen > DDZ_RES_LINE_MAX || (clen % 4) != 0 ||
            !ddz_b64_is_valid_chunk(chunk_tok, clen)) {
            handle_rx_failure(c, "invalid Base64 chunk");
            return;
        }
        dec_len = ddz_b64_decode(chunk_tok, clen, dec, (int)sizeof(dec));
        if (dec_len < 0 || c->rx_received + (size_t)dec_len > c->rx_cap) {
            handle_rx_failure(c, "RES_DATA decode or size overflow");
            return;
        }
        if (dec_len > 0) {
            memcpy(c->rx_buf + c->rx_received, dec, (size_t)dec_len);
            c->rx_received += (size_t)dec_len;
        }

        now = GetTickCount();
        if (c->rx_item.scope == DDZ_RES_SCOPE_THEME && !c->res_prejoin_done) {
            DWORD dt = now - c->rx_start_tick;
            uint64_t bps = (dt > 0u)
                ? (((uint64_t)c->rx_received * 1000u) / (uint64_t)dt)
                : ((uint64_t)c->rx_received * 1000u);
            int should_emit = ((c->rx_received - c->rx_last_emit_bytes) >= 16384u ||
                               (now - c->rx_last_emit_tick) >= 40u ||
                               c->rx_received == c->rx_cap) ? 1 : 0;

            EnterCriticalSection(&c->mu);
            c->progress.cur_item_done = (uint64_t)c->rx_received;
            c->progress.done_bytes = c->res_completed_bytes + (uint64_t)c->rx_received;
            c->progress.speed_bps = bps;
            if (should_emit) {
                emit_res_progress_locked(c);
                c->rx_last_emit_tick = now;
                c->rx_last_emit_bytes = c->rx_received;
            }
            LeaveCriticalSection(&c->mu);
        }
        return;
    }

    if (strcmp(cmd, "RES_END") == 0) {
        char* key_tok = next_tok(&p);
        char cache_dir[DDZ_RES_PATH_MAX];
        char cached_path[DDZ_RES_PATH_MAX];
        ClientResItem done_item;
        unsigned char* raw_data;
        size_t raw_len;

        if (!c->rx_active || !c->rx_began) return;
        if (!key_tok || strcmp(key_tok, c->rx_item.key) != 0) return;

        if ((uint64_t)c->rx_received != c->rx_expected_size) {
            handle_rx_failure(c, "size mismatch");
            return;
        }

        if (c->rx_item.scope == DDZ_RES_SCOPE_THEME && !c->res_prejoin_done) {
            EnterCriticalSection(&c->mu);
            c->progress.stage = DDZ_RES_STAGE_VERIFYING;
            emit_res_progress_locked(c);
            LeaveCriticalSection(&c->mu);
        }

        EnterCriticalSection(&c->mu);
        snprintf(cache_dir, sizeof(cache_dir), "%s", c->cache_dir);
        LeaveCriticalSection(&c->mu);

        if (ddz_res_cache_store_verified(cache_dir, c->rx_item.sha256,
                                         c->rx_item.type, c->rx_buf, c->rx_received,
                                         cached_path, (int)sizeof(cached_path)) != 0) {
            handle_rx_failure(c, "sha256 verification failed");
            return;
        }

        /* 校验与缓存落盘成功 */
        done_item = c->rx_item;
        raw_data = c->rx_buf;
        raw_len = c->rx_received;
        c->rx_buf = NULL;
        c->rx_cap = 0u;
        c->rx_received = 0u;
        c->rx_expected_size = 0u;
        c->rx_began = 0;
        c->rx_active = 0;
        c->rx_retry_count = 0;

        EnterCriticalSection(&c->mu);
        if (done_item.scope == DDZ_RES_SCOPE_THEME) {
            set_ready_res_locked(c, done_item.key, cached_path);
        }
        if (done_item.scope == DDZ_RES_SCOPE_THEME && !c->res_prejoin_done) {
            c->res_completed_bytes += done_item.size;
            c->progress.done_items++;
            c->progress.done_bytes = c->res_completed_bytes;
            c->progress.cur_item_done = done_item.size;
            c->progress.retry_count = 0;
            emit_res_progress_locked(c);
        }
        LeaveCriticalSection(&c->mu);

        if (done_item.scope == DDZ_RES_SCOPE_DYNAMIC) {
            apply_dynamic_bytes(c, done_item.key, raw_data, raw_len);
        }
        free(raw_data);

        pump_res_queue(c);
        return;
    }

    if (strcmp(cmd, "RES_NOTIFY") == 0) {
        char* key_tok = next_tok(&p);
        char* type_tok = next_tok(&p);
        char* scope_tok = next_tok(&p);
        char* size_tok = next_tok(&p);
        char* sha_tok = next_tok(&p);
        int scope = DDZ_RES_SCOPE_DYNAMIC;
        uint64_t fsize;
        int seat = -1;
        int kind = 0;

        if (!key_tok || !type_tok || !scope_tok || !size_tok || !sha_tok) return;
        if (!ddz_res_key_is_valid(key_tok)) return;
        if (ddz_res_scope_from_str(scope_tok, &scope) != 0) {
            scope = DDZ_RES_SCOPE_DYNAMIC;
        }
        fsize = tou64(size_tok, 0u);
        parse_seat_res_key(key_tok, &seat, &kind);

        /* 清空通知：size == 0 或 sha256 == "-" */
        if (fsize == 0u || strcmp(sha_tok, "-") == 0) {
            cancel_queued_res(c, key_tok);
            EnterCriticalSection(&c->mu);
            remove_ready_res_locked(c, key_tok);
            if (kind == 1 && seat >= 0 && seat < DDZ_NUM_SEATS) {
                clear_seat_avatar_locked(c, seat);
                memset(&e, 0, sizeof(e));
                e.type = DDZ_EV_AVATAR;
                e.seat = seat;
                e.value = 0;
                enqueue_event_locked(c, &e);
            } else if (kind == 2 && seat >= 0 && seat < DDZ_NUM_SEATS) {
                c->seat_user_id[seat][0] = '\0';
                memset(&e, 0, sizeof(e));
                e.type = DDZ_EV_PROFILE;
                e.seat = seat;
                enqueue_event_locked(c, &e);
            }
            LeaveCriticalSection(&c->mu);
            pump_res_queue(c);
            return;
        }

        if (fsize > (uint64_t)DDZ_RES_MAX_FILE_BYTES ||
            !ddz_res_type_is_valid(type_tok) ||
            !ddz_sha256_is_valid_hex(sha_tok)) {
            return;
        }

        /* 抑制本人入座/上传期间服务端初始默认头像或档案的过期通知 */
        if (kind == 1 || kind == 2) {
            int skip_stale = 0;
            EnterCriticalSection(&c->mu);
            if (seat == c->my_seat) {
                char* pend = (kind == 1) ? c->pending_own_avatar_sha256
                                         : c->pending_own_profile_sha256;
                if (pend[0] != '\0') {
                    if (strcmp(sha_tok, pend) != 0) {
                        skip_stale = 1;
                    } else {
                        pend[0] = '\0';
                    }
                }
            }
            LeaveCriticalSection(&c->mu);
            if (skip_stale) return;
        }

        /* 优先查本地内容寻址缓存：命中则零网络传输直接应用 */
        {
            char cache_dir[DDZ_RES_PATH_MAX];
            char cached_path[DDZ_RES_PATH_MAX];

            EnterCriticalSection(&c->mu);
            snprintf(cache_dir, sizeof(cache_dir), "%s", c->cache_dir);
            LeaveCriticalSection(&c->mu);

            if (ddz_res_cache_lookup_verified(cache_dir, sha_tok, type_tok,
                                              fsize, cached_path,
                                              (int)sizeof(cached_path)) == 1) {
                if (scope == DDZ_RES_SCOPE_THEME) {
                    EnterCriticalSection(&c->mu);
                    set_ready_res_locked(c, key_tok, cached_path);
                    LeaveCriticalSection(&c->mu);
                }
                apply_dynamic_from_cache(c, key_tok, cached_path);
                return;
            }
        }

        /* 缓存未命中：入队并串行拉取 */
        {
            ClientResItem item;
            memset(&item, 0, sizeof(item));
            snprintf(item.key, sizeof(item.key), "%s", key_tok);
            snprintf(item.type, sizeof(item.type), "%s", type_tok);
            item.scope = scope;
            item.size = fsize;
            snprintf(item.sha256, sizeof(item.sha256), "%s", sha_tok);
            enqueue_dl_item(c, &item);
            pump_res_queue(c);
        }
        return;
    }

    /* 若正在下载资源且服务端返回资源相关错误，转入重试/告警处理 */
    if (strcmp(cmd, "ERR") == 0) {
        char* p_copy = p;
        int code = toi(next_tok(&p_copy), 0);
        char* txt = next_tok(&p_copy);
        if (c->rx_active &&
            (code == DDZ_ERR_RES_NOT_FOUND ||
             code == DDZ_ERR_RES_INVALID ||
             code == DDZ_ERR_RES_TOO_LARGE)) {
            handle_rx_failure(c, (txt && *txt) ? txt : "server error");
            return;
        }
    }

    /* -------------------- 常规牌局与房间协议指令 -------------------- */

    EnterCriticalSection(&c->mu);

    if (strcmp(cmd, "HELLO") == 0) {
        next_tok(&p);                                    /* version */
        c->my_seat = toi(next_tok(&p), -1);
        c->connected = 1;
        InterlockedExchange(&c->connecting, 0);
        e.type = DDZ_EV_CONNECTED;
        e.seat = c->my_seat;
        need_upload_own_dynamic = 1;
        uploaded_seat = c->my_seat;
    } else if (strcmp(cmd, "SEAT") == 0) {
        int seat = toi(next_tok(&p), -1);
        char* nick = next_tok(&p);
        if (seat >= 0 && seat < DDZ_NUM_SEATS) {
            snprintf(c->nick[seat], DDZ_NICK_LEN, "%s", nick ? nick : "");
        }
        e.type = DDZ_EV_SEAT;
        e.seat = seat;
        if (nick) snprintf(e.text, sizeof(e.text), "%s", nick);
    } else if (strcmp(cmd, "SEAT_LEAVE") == 0) {
        int seat = toi(next_tok(&p), -1);
        if (seat >= 0 && seat < DDZ_NUM_SEATS) {
            char key_buf[DDZ_RES_KEY_LEN];
            c->nick[seat][0] = '\0';
            c->seat_user_id[seat][0] = '\0';
            clear_seat_avatar_locked(c, seat);
            snprintf(key_buf, sizeof(key_buf), "seat.%d.avatar", seat);
            remove_ready_res_locked(c, key_buf);
            cancel_queued_res(c, key_buf);
            snprintf(key_buf, sizeof(key_buf), "seat.%d.profile", seat);
            remove_ready_res_locked(c, key_buf);
            cancel_queued_res(c, key_buf);
        }
        e.type = DDZ_EV_SEAT_LEAVE;
        e.seat = seat;
    } else if (strcmp(cmd, "START") == 0) {
        c->phase = DDZ_PHASE_BIDDING;
        c->landlord = -1;
        c->base = 0;
        c->mult = 1;
        e.type = DDZ_EV_START;
        e.value = toi(next_tok(&p), -1);
    } else if (strcmp(cmd, "HAND") == 0) {
        char* t;
        c->hand_n = 0;
        while ((t = next_tok(&p)) != NULL && c->hand_n < DDZ_MAX_HAND) {
            e.cards[e.ncards++] = toi(t, -1);
            c->hand[c->hand_n++] = e.cards[e.ncards - 1];
        }
        e.type = DDZ_EV_HAND;
        e.seat = c->my_seat;
        e.ncards = c->hand_n;
    } else if (strcmp(cmd, "COUNT") == 0) {
        int i;
        e.type = DDZ_EV_COUNT;
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            int v = toi(next_tok(&p), 0);
            c->counts[i] = v;
            e.cards[i] = v;
        }
        e.ncards = DDZ_NUM_SEATS;
    } else if (strcmp(cmd, "BID_TURN") == 0) {
        e.type = DDZ_EV_BID_TURN;
        e.seat = toi(next_tok(&p), -1);
        e.value = toi(next_tok(&p), 0);
        c->turn = e.seat;
    } else if (strcmp(cmd, "BID_DONE") == 0) {
        e.type = DDZ_EV_BID_DONE;
        e.seat = toi(next_tok(&p), -1);
        e.value = toi(next_tok(&p), 0);
    } else if (strcmp(cmd, "LANDLORD") == 0) {
        int i;
        e.type = DDZ_EV_LANDLORD;
        c->landlord = toi(next_tok(&p), -1);
        e.seat = c->landlord;
        for (i = 0; i < 3; ++i) e.cards[i] = toi(next_tok(&p), -1);
        e.ncards = 3;
        c->base = toi(next_tok(&p), 0);
        e.value = c->base;
    } else if (strcmp(cmd, "REDEAL") == 0) {
        e.type = DDZ_EV_REDEAL;
        c->phase = DDZ_PHASE_BIDDING;
    } else if (strcmp(cmd, "TURN") == 0) {
        e.type = DDZ_EV_TURN;
        e.seat = toi(next_tok(&p), -1);
        e.lead = toi(next_tok(&p), 0);
        e.last_seat = toi(next_tok(&p), -1);
        e.last_type = toi(next_tok(&p), 0);
        e.last_main = toi(next_tok(&p), 0);
        e.last_len = toi(next_tok(&p), 0);
        c->turn = e.seat;
        c->phase = DDZ_PHASE_PLAYING;
    } else if (strcmp(cmd, "PLAYED") == 0) {
        int i, n;
        e.type = DDZ_EV_PLAYED;
        e.seat = toi(next_tok(&p), -1);
        e.value = toi(next_tok(&p), 0);            /* 牌型 */
        next_tok(&p);                              /* main */
        n = toi(next_tok(&p), 0);
        if (n < 0) n = 0;
        if (n > DDZ_MAX_HAND) n = DDZ_MAX_HAND;
        for (i = 0; i < n; ++i) {
            char* t = next_tok(&p);
            if (!t) break;
            e.cards[e.ncards++] = toi(t, -1);
        }
    } else if (strcmp(cmd, "PASSED") == 0) {
        e.type = DDZ_EV_PASSED;
        e.seat = toi(next_tok(&p), -1);
    } else if (strcmp(cmd, "MULT") == 0) {
        c->mult = toi(next_tok(&p), 1);
        e.type = DDZ_EV_MULT;
        e.value = c->mult;
    } else if (strcmp(cmd, "OVER") == 0) {
        int side = toi(next_tok(&p), 0);
        int seat = toi(next_tok(&p), -1);
        c->base = toi(next_tok(&p), 0);
        c->mult = toi(next_tok(&p), 1);
        c->phase = DDZ_PHASE_OVER;
        e.type = DDZ_EV_OVER;
        e.seat = seat;
        e.value = side;
    } else if (strcmp(cmd, "ERR") == 0) {
        int code = toi(next_tok(&p), 0);
        char* txt = next_tok(&p);
        if (code == DDZ_ERR_RES_INVALID || code == DDZ_ERR_RES_TOO_LARGE) {
            c->pending_own_avatar_sha256[0] = '\0';
            c->pending_own_profile_sha256[0] = '\0';
        }
        if (!c->connected) {
            InterlockedExchange(&c->connecting, 0);
        }
        e.type = DDZ_EV_ERROR;
        e.value = code;
        if (txt) snprintf(e.text, sizeof(e.text), "%s", txt);
    } else if (strcmp(cmd, "INFO") == 0) {
        e.type = DDZ_EV_INFO;
        snprintf(e.text, sizeof(e.text), "%s", p ? p : "");
    } else if (strcmp(cmd, "REMATCH_REQ") == 0) {
        int seat = toi(next_tok(&p), -1);
        char* nick = next_tok(&p);
        e.type = DDZ_EV_REMATCH_REQ;
        e.seat = seat;
        if (nick && *nick) {
            snprintf(e.text, sizeof(e.text), "%s", nick);
        } else if (seat >= 0 && seat < DDZ_NUM_SEATS && c->nick[seat][0] != '\0') {
            snprintf(e.text, sizeof(e.text), "%s", c->nick[seat]);
        }
    } else if (strcmp(cmd, "MSG") == 0) {
        char* seat_tok = next_tok(&p);
        char* id_tok = next_tok(&p);
        char* scope_tok = next_tok(&p);
        int seat = toi(seat_tok, -1);
        int msg_id = toi(id_tok, -1);
        int scope = -1;
        const char* txt;
        if (!seat_tok || !id_tok || !scope_tok ||
            seat < 0 || seat >= DDZ_NUM_SEATS) {
            LeaveCriticalSection(&c->mu);
            return;
        }
        if (strcmp(scope_tok, "GLOBAL") == 0) {
            scope = DDZ_MSG_SCOPE_GLOBAL;
        } else if (strcmp(scope_tok, "FARMERS") == 0) {
            scope = DDZ_MSG_SCOPE_FARMERS;
        } else {
            LeaveCriticalSection(&c->mu);
            return;
        }
        e.type = DDZ_EV_MSG;
        e.seat = seat;
        e.value = msg_id;
        e.scope = scope;
        txt = ddz_msg_catalog_text(&c->msg_catalog, msg_id);
        if (txt) {
            snprintf(e.text, sizeof(e.text), "%s", txt);
        }
    } else if (strcmp(cmd, "PONG") == 0) {
        LeaveCriticalSection(&c->mu);
        return;
    } else {
        LeaveCriticalSection(&c->mu);
        return;
    }

    enqueue_event_locked(c, &e);
    LeaveCriticalSection(&c->mu);

    if (need_upload_own_dynamic && uploaded_seat >= 0 && uploaded_seat < DDZ_NUM_SEATS) {
        unsigned char* av_copy = NULL;
        int av_len = 0;
        char uid_copy[DDZ_USER_ID_LEN];
        char nick_copy[DDZ_NICK_LEN];
        char av_key[DDZ_RES_KEY_LEN];
        char prof_key[DDZ_RES_KEY_LEN];
        char prof_buf[256];
        int prof_len;

        EnterCriticalSection(&c->mu);
        if (c->local_avatar_raw && c->local_avatar_raw_len > 0) {
            av_len = c->local_avatar_raw_len;
            av_copy = (unsigned char*)malloc((size_t)av_len);
            if (av_copy) {
                memcpy(av_copy, c->local_avatar_raw, (size_t)av_len);
                ddz_sha256_bytes_hex(av_copy, (size_t)av_len,
                                     c->pending_own_avatar_sha256);
            }
        }
        snprintf(uid_copy, sizeof(uid_copy), "%s", c->local_user_id);
        snprintf(nick_copy, sizeof(nick_copy), "%s",
                 c->connect_nick[0] ? c->connect_nick : "player");
        prof_len = ddz_profile_format(uid_copy, nick_copy, prof_buf, (int)sizeof(prof_buf));
        if (prof_len > 0) {
            ddz_sha256_bytes_hex((const unsigned char*)prof_buf, (size_t)prof_len,
                                 c->pending_own_profile_sha256);
        }
        LeaveCriticalSection(&c->mu);

        if (av_copy) {
            snprintf(av_key, sizeof(av_key), "seat.%d.avatar", uploaded_seat);
            send_res_put(c, av_key, av_copy, av_len);
            free(av_copy);
        }

        if (prof_len > 0) {
            snprintf(prof_key, sizeof(prof_key), "seat.%d.profile", uploaded_seat);
            send_res_put(c, prof_key, (const unsigned char*)prof_buf, prof_len);
        }
    }
}

/* --------------------------------------------------------------- 收包线程 */

static void recv_loop(DdzClient* c)
{
    char line[DDZ_RES_LINE_MAX + 1];

    while (InterlockedCompareExchange(&c->alive, 0, 0) != 0) {
        int r;
        int has_out = 0;

        if (!c->conn) break;

        EnterCriticalSection(&c->send_mu);
        if (c->conn && net_has_pending(c->conn)) {
            if (net_send_pending(c->conn) < 0) {
                LeaveCriticalSection(&c->send_mu);
                fail_and_disconnect(c, "send error");
                break;
            }
            has_out = net_has_pending(c->conn);
        }
        LeaveCriticalSection(&c->send_mu);

        r = net_recv_line(c->conn, line, (int)sizeof(line));
        if (r > 0) {
            c->res_last_rx_tick = GetTickCount();
            on_line(c, line);
            continue;
        }
        if (r == 0) {
            DWORD now = GetTickCount();
            int is_conn_phase = (InterlockedCompareExchange(&c->connecting, 0, 0) != 0) ? 1 : 0;
            int timeout_ms = (c->connect_timeout_ms > 0)
                           ? c->connect_timeout_ms
                           : DDZ_CONNECT_TIMEOUT_MS;

            if (!c->res_policy_received) {
                /* 尚未收到 RES_POLICY：沿用建连超时 */
                if (c->async_connect && is_conn_phase &&
                    (int)(now - c->connect_start_tick) >= timeout_ms) {
                    fail_and_disconnect(c, "connect timeout");
                    break;
                }
            } else if (!c->res_prejoin_done) {
                /* 已进入资源下载阶段：切换为 15s 停滞超时，不再触发 5s 建连超时 */
                if ((int)(now - c->res_last_rx_tick) >= DDZ_RES_STALL_TIMEOUT_MS) {
                    if (c->rx_active) {
                        handle_rx_failure(c, "download stall timeout");
                    } else {
                        fail_and_disconnect(c, "resource manifest timeout");
                        break;
                    }
                }
            } else if (!c->connected) {
                /* 已发 JOIN 等待 HELLO */
                if (c->async_connect && is_conn_phase &&
                    (int)(now - c->join_sent_tick) >= timeout_ms) {
                    fail_and_disconnect(c, "connect timeout");
                    break;
                }
            } else if (c->rx_active) {
                /* 入座后动态资源下载停滞超时 */
                if ((int)(now - c->res_last_rx_tick) >= DDZ_RES_STALL_TIMEOUT_MS) {
                    handle_rx_failure(c, "download stall timeout");
                }
            }

            /* 没有完整行：睡 1ms/5ms 再看，避免空转烧 CPU */
            Sleep(has_out ? 1 : 5);
            continue;
        }

        /* -1 对端关闭 / -2 出错 / -3 超长：都当成断线 */
        {
            const char* reason = (r == -1) ? "connection closed"
                               : ((r == -3) ? "line too long" : "recv error");
            fail_and_disconnect(c, reason);
            break;
        }
    }
}

static int async_connect_phase(DdzClient* c)
{
    NetConn* conn;
    char err_msg[256];
    DWORD start_tick = GetTickCount();
    int timeout_ms = (c->connect_timeout_ms > 0) ? c->connect_timeout_ms : DDZ_CONNECT_TIMEOUT_MS;
    int connected_tcp = 0;

    c->connect_start_tick = start_tick;
    err_msg[0] = '\0';
    conn = net_connect_begin_host(c->connect_host, c->connect_port,
                                  err_msg, (int)sizeof(err_msg));
    if (!conn) {
        if (InterlockedCompareExchange(&c->alive, 0, 0) != 0) {
            fail_and_disconnect(c, err_msg[0] ? err_msg : "connect failed");
        } else {
            InterlockedExchange(&c->connecting, 0);
        }
        return 0;
    }

    while (InterlockedCompareExchange(&c->alive, 0, 0) != 0) {
        DWORD elapsed = GetTickCount() - start_tick;
        int rem = timeout_ms - (int)elapsed;
        int slice_ms;
        SOCKET sh;
        fd_set wr, ex;
        struct timeval tv;
        int rc;

        if (rem <= 0) {
            net_close(conn);
            fail_and_disconnect(c, "connect timeout");
            return 0;
        }
        slice_ms = (rem < 50) ? rem : 50;

        sh = (SOCKET)net_handle(conn);
        if (sh == INVALID_SOCKET) {
            net_close(conn);
            fail_and_disconnect(c, "invalid socket");
            return 0;
        }

        FD_ZERO(&wr);
        FD_ZERO(&ex);
        FD_SET(sh, &wr);
        FD_SET(sh, &ex);
        tv.tv_sec = 0;
        tv.tv_usec = slice_ms * 1000;

        rc = select(0, NULL, &wr, &ex, &tv);
        if (rc < 0) {
            snprintf(err_msg, sizeof(err_msg), "select (wsa=%d)", WSAGetLastError());
            net_close(conn);
            fail_and_disconnect(c, err_msg);
            return 0;
        }
        if (rc == 0) continue;

        if (FD_ISSET(sh, &ex)) {
            int wsa = 0;
            net_connect_check_err(conn, &wsa);
            if (wsa != 0) snprintf(err_msg, sizeof(err_msg), "connect (wsa=%d)", wsa);
            else snprintf(err_msg, sizeof(err_msg), "connect failed");
            net_close(conn);
            fail_and_disconnect(c, err_msg);
            return 0;
        }
        if (FD_ISSET(sh, &wr)) {
            int wsa = 0;
            if (net_connect_check_err(conn, &wsa) == 1) {
                connected_tcp = 1;
                break;
            }
            if (wsa != 0) snprintf(err_msg, sizeof(err_msg), "connect (wsa=%d)", wsa);
            else snprintf(err_msg, sizeof(err_msg), "connect failed");
            net_close(conn);
            fail_and_disconnect(c, err_msg);
            return 0;
        }
    }

    if (!connected_tcp) {
        net_close(conn);
        InterlockedExchange(&c->connecting, 0);
        return 0;
    }

    /* TCP 连上后先发 RES_HELLO，待资源阶段完成后再发 JOIN */
    if (net_send_line(conn, "RES_HELLO") != 0) {
        net_close(conn);
        fail_and_disconnect(c, "send RES_HELLO failed");
        return 0;
    }

    while (InterlockedCompareExchange(&c->alive, 0, 0) != 0) {
        int pend = net_send_pending(conn);
        if (pend < 0) {
            net_close(conn);
            fail_and_disconnect(c, "send RES_HELLO failed");
            return 0;
        }
        if (pend == 0) break;
        if ((int)(GetTickCount() - start_tick) >= timeout_ms) {
            net_close(conn);
            fail_and_disconnect(c, "connect timeout");
            return 0;
        }
        Sleep(5);
    }

    if (InterlockedCompareExchange(&c->alive, 0, 0) == 0) {
        net_close(conn);
        InterlockedExchange(&c->connecting, 0);
        return 0;
    }

    EnterCriticalSection(&c->mu);
    c->conn = conn;
    c->res_last_rx_tick = GetTickCount();
    c->progress.stage = DDZ_RES_STAGE_MANIFEST;
    emit_res_progress_locked(c);
    LeaveCriticalSection(&c->mu);
    return 1;
}

static DWORD WINAPI recv_thread_proc(LPVOID arg)
{
    DdzClient* c = (DdzClient*)arg;
    if (c->async_connect) {
        if (!async_connect_phase(c)) return 0;
    }
    recv_loop(c);
    return 0;
}

/* --------------------------------------------------------------- 生命周期 */

DdzClient* ddz_client_new(void)
{
    DdzClient* c;

    if (net_init() != 0) return NULL;

    c = (DdzClient*)calloc(1, sizeof(DdzClient));
    if (!c) { net_shutdown(); return NULL; }

    InitializeCriticalSection(&c->mu);
    InitializeCriticalSection(&c->send_mu);
    c->my_seat = -1;
    c->phase = DDZ_PHASE_WAITING;
    c->turn = -1;
    c->landlord = -1;
    c->mult = 1;
    ddz_msg_catalog_init_default(&c->msg_catalog);
    ddz_res_default_cache_dir(c->cache_dir, (int)sizeof(c->cache_dir));
    c->local_user_id[0] = '\0';
    snprintf(c->res_manifest_sha256, sizeof(c->res_manifest_sha256), "-");
    set_local_avatar_default_locked(c);
    return c;
}

/* 必须在持有 c->mu 锁时调用（此时收包线程未运行） */
static void reset_mirror_locked(DdzClient* c)
{
    int i;
    c->q_head = 0;
    c->q_count = 0;
    c->err[0] = '\0';
    c->my_seat = -1;
    c->phase = DDZ_PHASE_WAITING;
    c->turn = -1;
    c->landlord = -1;
    c->base = 0;
    c->mult = 1;
    memset(c->counts, 0, sizeof(c->counts));
    memset(c->hand, 0, sizeof(c->hand));
    c->hand_n = 0;
    c->connected = 0;
    memset(c->nick, 0, sizeof(c->nick));
    memset(c->seat_user_id, 0, sizeof(c->seat_user_id));
    c->pending_own_avatar_sha256[0] = '\0';
    c->pending_own_profile_sha256[0] = '\0';
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        clear_seat_avatar_locked(c, i);
    }

    ddz_msg_catalog_init_default(&c->msg_catalog);

    c->res_policy = DDZ_RES_POLICY_NONE;
    c->res_policy_received = 0;
    c->res_manifest_ended = 0;
    c->res_prejoin_done = 0;
    c->res_ack_status = DDZ_RES_ACK_SKIP;
    snprintf(c->res_manifest_sha256, sizeof(c->res_manifest_sha256), "-");
    c->res_completed_bytes = 0u;
    c->res_theme_failed = 0;
    c->res_last_rx_tick = 0u;
    c->join_sent_tick = 0u;
    memset(&c->progress, 0, sizeof(c->progress));

    c->manifest_count = 0;
    c->post_manifest_dyn_count = 0;
    c->dl_queue_count = 0;
    c->ready_res_count = 0;
    c->res_warning_count = 0;
    memset(c->res_warnings, 0, sizeof(c->res_warnings));

    clear_rx_state(c);
    c->rx_active = 0;
    c->rx_retry_count = 0;
}

int ddz_client_connect(DdzClient* c, const char* host, int port, const char* nick)
{
    if (!c) return -1;
    if (c->conn || InterlockedCompareExchange(&c->alive, 0, 0) != 0) return -1;

    if (c->th) {
        WaitForSingleObject(c->th, INFINITE);
        CloseHandle(c->th);
        c->th = NULL;
    }

    EnterCriticalSection(&c->mu);
    reset_mirror_locked(c);
    snprintf(c->connect_nick, sizeof(c->connect_nick), "%s",
             (nick && *nick) ? nick : "player");
    LeaveCriticalSection(&c->mu);

    c->async_connect = 0;
    InterlockedExchange(&c->connecting, 0);

    c->conn = net_connect(host, port);
    if (!c->conn) {
        EnterCriticalSection(&c->mu);
        snprintf(c->err, sizeof(c->err), "%s", net_last_error());
        LeaveCriticalSection(&c->mu);
        return -1;
    }

    /* 先发 RES_HELLO 进入资源协商阶段，完成后自动发 RES_ACK + JOIN */
    if (net_send_line(c->conn, "RES_HELLO") != 0) {
        net_close(c->conn);
        c->conn = NULL;
        return -1;
    }

    EnterCriticalSection(&c->mu);
    c->res_last_rx_tick = GetTickCount();
    c->progress.stage = DDZ_RES_STAGE_MANIFEST;
    emit_res_progress_locked(c);
    LeaveCriticalSection(&c->mu);

    InterlockedExchange(&c->alive, 1);
    c->th = CreateThread(NULL, 0, recv_thread_proc, c, 0, NULL);
    if (!c->th) {
        InterlockedExchange(&c->alive, 0);
        EnterCriticalSection(&c->mu);
        snprintf(c->err, sizeof(c->err), "CreateThread failed");
        LeaveCriticalSection(&c->mu);
        net_close(c->conn);
        c->conn = NULL;
        return -1;
    }
    return 0;
}

int ddz_client_connect_async(DdzClient* c, const char* host, int port,
                             const char* nick, int timeout_ms)
{
    if (!c) return -1;
    if (!host || !*host || port <= 0 || port > 65535) {
        EnterCriticalSection(&c->mu);
        snprintf(c->err, sizeof(c->err), "invalid address");
        LeaveCriticalSection(&c->mu);
        return -1;
    }
    if (c->conn || InterlockedCompareExchange(&c->alive, 0, 0) != 0 ||
        InterlockedCompareExchange(&c->connecting, 0, 0) != 0) {
        return -1;
    }

    if (c->th) {
        WaitForSingleObject(c->th, INFINITE);
        CloseHandle(c->th);
        c->th = NULL;
    }

    EnterCriticalSection(&c->mu);
    reset_mirror_locked(c);
    c->progress.stage = DDZ_RES_STAGE_CONNECTING;
    emit_res_progress_locked(c);
    LeaveCriticalSection(&c->mu);

    c->async_connect = 1;
    snprintf(c->connect_host, sizeof(c->connect_host), "%s", host);
    c->connect_port = port;
    snprintf(c->connect_nick, sizeof(c->connect_nick), "%s",
             (nick && *nick) ? nick : "player");
    c->connect_timeout_ms = (timeout_ms > 0) ? timeout_ms : DDZ_CONNECT_TIMEOUT_MS;

    InterlockedExchange(&c->connecting, 1);
    InterlockedExchange(&c->alive, 1);
    c->th = CreateThread(NULL, 0, recv_thread_proc, c, 0, NULL);
    if (!c->th) {
        InterlockedExchange(&c->alive, 0);
        InterlockedExchange(&c->connecting, 0);
        c->async_connect = 0;
        EnterCriticalSection(&c->mu);
        snprintf(c->err, sizeof(c->err), "CreateThread failed");
        LeaveCriticalSection(&c->mu);
        return -1;
    }
    return 0;
}

int ddz_client_connecting(DdzClient* c)
{
    if (!c) return 0;
    return InterlockedCompareExchange(&c->connecting, 0, 0) ? 1 : 0;
}

void ddz_client_close(DdzClient* c)
{
    if (!c) return;

    InterlockedExchange(&c->alive, 0);
    if (c->th) {
        WaitForSingleObject(c->th, INFINITE);
        CloseHandle(c->th);
        c->th = NULL;
    }
    InterlockedExchange(&c->connecting, 0);
    if (c->conn) {
        net_close(c->conn);
        c->conn = NULL;
    }
    EnterCriticalSection(&c->mu);
    c->connected = 0;
    clear_rx_state(c);
    c->rx_active = 0;
    LeaveCriticalSection(&c->mu);
}

void ddz_client_free(DdzClient* c)
{
    int i;
    if (!c) return;
    ddz_client_close(c);
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        clear_seat_avatar_locked(c, i);
    }
    clear_rx_state(c);
    free(c->local_avatar_raw);
    c->local_avatar_raw = NULL;
    c->local_avatar_raw_len = 0;
    DeleteCriticalSection(&c->send_mu);
    DeleteCriticalSection(&c->mu);
    free(c);
    net_shutdown();
}

/* --------------------------------------------------------------- 命令 */

int ddz_client_ready(DdzClient* c) { return send_cmd(c, "READY"); }
int ddz_client_bid(DdzClient* c, int score) { return send_cmd(c, "BID %d", score); }
int ddz_client_pass(DdzClient* c) { return send_cmd(c, "PASS"); }
int ddz_client_ping(DdzClient* c) { return send_cmd(c, "PING"); }
int ddz_client_sync(DdzClient* c) { return send_cmd(c, "SYNC"); }

int ddz_client_send_msg(DdzClient* c, int msg_id, int scope)
{
    if (!c) return -1;
    if (scope != DDZ_MSG_SCOPE_GLOBAL && scope != DDZ_MSG_SCOPE_FARMERS) {
        EnterCriticalSection(&c->mu);
        snprintf(c->err, sizeof(c->err), "invalid message scope");
        LeaveCriticalSection(&c->mu);
        return -1;
    }
    return send_cmd(c, "MSG %d %s", msg_id,
                    (scope == DDZ_MSG_SCOPE_FARMERS) ? "FARMERS" : "GLOBAL");
}

int ddz_client_play(DdzClient* c, const int* cards, int n)
{
    char buf[DDZ_LINE_MAX];
    int i, m;
    NetConn* conn;
    int send_rc;

    if (!c) return -1;
    EnterCriticalSection(&c->mu);
    conn = c->conn;
    LeaveCriticalSection(&c->mu);
    if (!conn) return -1;
    if (!cards || n <= 0 || n > DDZ_MAX_HAND) return -1;

    m = snprintf(buf, sizeof(buf), "PLAY");
    for (i = 0; i < n; ++i) {
        int w;
        if (m >= (int)sizeof(buf) - 6) break;
        w = snprintf(buf + m, sizeof(buf) - (size_t)m, " %d", cards[i]);
        if (w < 0) break;
        m += w;
    }
    EnterCriticalSection(&c->send_mu);
    send_rc = net_send_line(conn, buf);
    LeaveCriticalSection(&c->send_mu);
    if (send_rc != 0) return -1;
    return 0;
}

/* --------------------------------------------------------------- poll */

int ddz_client_poll(DdzClient* c, DdzEvent* out, int max_events)
{
    int n = 0;

    if (!c || !out || max_events <= 0) return 0;

    EnterCriticalSection(&c->mu);
    while (c->q_count > 0 && n < max_events) {
        out[n++] = c->q[c->q_head];
        c->q_head = (c->q_head + 1) % EV_QUEUE_MAX;
        c->q_count--;
    }
    if (!c->connected && c->q_count == 0 && InterlockedCompareExchange(&c->alive, 0, 0) == 0) {
        LeaveCriticalSection(&c->mu);
        return -1;
    }
    LeaveCriticalSection(&c->mu);
    return n;
}

const char* ddz_client_last_error(DdzClient* c)
{
    return c ? c->err : "";
}

/* --------------------------------------------------------------- 镜像 */

int ddz_client_my_seat(DdzClient* c)
{
    int v;
    if (!c) return -1;
    EnterCriticalSection(&c->mu);
    v = c->my_seat;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_phase(DdzClient* c)
{
    int v;
    if (!c) return DDZ_PHASE_WAITING;
    EnterCriticalSection(&c->mu);
    v = c->phase;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_turn(DdzClient* c)
{
    int v;
    if (!c) return -1;
    EnterCriticalSection(&c->mu);
    v = c->turn;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_landlord(DdzClient* c)
{
    int v;
    if (!c) return -1;
    EnterCriticalSection(&c->mu);
    v = c->landlord;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_mult(DdzClient* c)
{
    int v;
    if (!c) return 1;
    EnterCriticalSection(&c->mu);
    v = c->mult;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_base(DdzClient* c)
{
    int v;
    if (!c) return 0;
    EnterCriticalSection(&c->mu);
    v = c->base;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_connected(DdzClient* c)
{
    int v;
    if (!c) return 0;
    EnterCriticalSection(&c->mu);
    v = c->connected;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_count(DdzClient* c, int seat)
{
    int v;
    if (!c || seat < 0 || seat >= DDZ_NUM_SEATS) return 0;
    EnterCriticalSection(&c->mu);
    v = c->counts[seat];
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_hand(DdzClient* c, int* out, int cap)
{
    int i, k;
    if (!c || !out || cap <= 0) return 0;
    EnterCriticalSection(&c->mu);
    k = (c->hand_n < cap) ? c->hand_n : cap;
    for (i = 0; i < k; ++i) out[i] = c->hand[i];
    LeaveCriticalSection(&c->mu);
    return k;
}

int ddz_client_nick(DdzClient* c, int seat, char* out, int cap)
{
    int len;
    if (!c || !out || cap <= 0 || seat < 0 || seat >= DDZ_NUM_SEATS) return 0;
    EnterCriticalSection(&c->mu);
    snprintf(out, (size_t)cap, "%s", c->nick[seat]);
    len = (int)strlen(out);
    LeaveCriticalSection(&c->mu);
    return len;
}

/* --------------------------------------------------------------- 头像 API */

static int set_local_avatar_raw_and_upload(DdzClient* c,
                                           const unsigned char* raw,
                                           int raw_len,
                                           int is_custom)
{
    unsigned char* copy;
    int is_conn = 0;
    int my_seat = -1;

    if (!c || !raw || raw_len <= 0) return -1;
    copy = (unsigned char*)malloc((size_t)raw_len);
    if (!copy) return -1;
    memcpy(copy, raw, (size_t)raw_len);

    EnterCriticalSection(&c->mu);
    free(c->local_avatar_raw);
    c->local_avatar_raw = copy;
    c->local_avatar_raw_len = raw_len;
    c->local_avatar_is_custom = is_custom ? 1 : 0;
    is_conn = c->connected;
    my_seat = c->my_seat;
    if (is_conn && my_seat >= 0 && my_seat < DDZ_NUM_SEATS) {
        ddz_sha256_bytes_hex(raw, (size_t)raw_len, c->pending_own_avatar_sha256);
    }
    LeaveCriticalSection(&c->mu);

    if (is_conn && my_seat >= 0 && my_seat < DDZ_NUM_SEATS) {
        char key[DDZ_RES_KEY_LEN];
        snprintf(key, sizeof(key), "seat.%d.avatar", my_seat);
        return send_res_put(c, key, raw, raw_len);
    }
    return 0;
}

int ddz_client_set_avatar_b64(DdzClient* c, const char* b64)
{
    if (!c) return -1;
    if (!b64 || !*b64) {
        return set_local_avatar_raw_and_upload(c,
                                               (const unsigned char*)DDZ_AVATAR_NONE_MAGIC,
                                               DDZ_AVATAR_NONE_MAGIC_LEN,
                                               0);
    }
    {
        size_t slen = strlen(b64);
        int is_magic = 0;
        unsigned char* raw;
        int raw_len;
        int rc;

        if (slen == 0u || slen > (size_t)DDZ_AVATAR_MAX_B64_LEN) return -1;
        if (!ddz_avatar_validate_b64(b64, (int)slen, &is_magic)) return -1;

        raw = (unsigned char*)malloc((size_t)DDZ_AVATAR_MAX_RAW_BYTES);
        if (!raw) return -1;
        raw_len = ddz_b64_decode(b64, (int)slen, raw, DDZ_AVATAR_MAX_RAW_BYTES);
        if (raw_len <= 0) {
            free(raw);
            return -1;
        }
        rc = set_local_avatar_raw_and_upload(c, raw, raw_len, is_magic ? 0 : 1);
        free(raw);
        return rc;
    }
}

int ddz_client_set_avatar_bmp(DdzClient* c, const unsigned char* bmp, int bmp_len)
{
    if (!c) return -1;
    if (!bmp || bmp_len <= 0) {
        return ddz_client_set_avatar_b64(c, NULL);
    }
    if (!ddz_avatar_validate_bmp(bmp, bmp_len, NULL, NULL, NULL)) {
        return -1;
    }
    return set_local_avatar_raw_and_upload(c, bmp, bmp_len, 1);
}

int ddz_client_seat_has_avatar(DdzClient* c, int seat)
{
    int v = 0;
    if (!c || seat < 0 || seat >= DDZ_NUM_SEATS) return 0;
    EnterCriticalSection(&c->mu);
    v = c->seat_avatar_is_custom[seat] ? 1 : 0;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_seat_avatar_b64(DdzClient* c, int seat, char* out, int cap)
{
    int len = 0;
    if (!c || !out || cap <= 0 || seat < 0 || seat >= DDZ_NUM_SEATS) return -1;
    out[0] = '\0';
    EnterCriticalSection(&c->mu);
    if (c->seat_avatar_b64[seat] && c->seat_avatar_b64_len[seat] > 0) {
        len = c->seat_avatar_b64_len[seat];
        if (cap <= len) {
            LeaveCriticalSection(&c->mu);
            return -1;
        }
        memcpy(out, c->seat_avatar_b64[seat], (size_t)len + 1u);
    }
    LeaveCriticalSection(&c->mu);
    return len;
}

int ddz_client_seat_avatar_bmp(DdzClient* c, int seat, unsigned char* out, int cap)
{
    int len = 0;
    if (!c || !out || cap <= 0 || seat < 0 || seat >= DDZ_NUM_SEATS) return -1;
    EnterCriticalSection(&c->mu);
    if (c->seat_avatar_is_custom[seat] &&
        c->seat_avatar_bmp[seat] &&
        c->seat_avatar_bmp_len[seat] > 0) {
        len = c->seat_avatar_bmp_len[seat];
        if (cap < len) {
            LeaveCriticalSection(&c->mu);
            return -1;
        }
        memcpy(out, c->seat_avatar_bmp[seat], (size_t)len);
    }
    LeaveCriticalSection(&c->mu);
    return len;
}

/* ----------------------------------------------------- 资源、档案与短消息 API */

int ddz_client_res_progress(DdzClient* c, DdzResProgress* out)
{
    if (!c || !out) return -1;
    EnterCriticalSection(&c->mu);
    *out = c->progress;
    LeaveCriticalSection(&c->mu);
    return 0;
}

int ddz_client_res_policy(DdzClient* c)
{
    int v;
    if (!c) return DDZ_RES_POLICY_NONE;
    EnterCriticalSection(&c->mu);
    v = c->res_policy;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_res_warning_count(DdzClient* c)
{
    int v;
    if (!c) return 0;
    EnterCriticalSection(&c->mu);
    v = c->res_warning_count;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_res_warning_text(DdzClient* c, int idx, char* out, int cap)
{
    int len = 0;
    if (!c || !out || cap <= 0) return 0;
    out[0] = '\0';
    EnterCriticalSection(&c->mu);
    if (idx >= 0 && idx < c->res_warning_count) {
        snprintf(out, (size_t)cap, "%s", c->res_warnings[idx]);
        len = (int)strlen(out);
    }
    LeaveCriticalSection(&c->mu);
    return len;
}

int ddz_client_res_path(DdzClient* c, const char* key, char* out, int cap)
{
    int len = 0;
    const char* path;
    if (!c || !key || !*key || !out || cap <= 0) return 0;
    out[0] = '\0';
    EnterCriticalSection(&c->mu);
    path = find_ready_res_locked(c, key);
    if (path) {
        snprintf(out, (size_t)cap, "%s", path);
        len = (int)strlen(out);
    }
    LeaveCriticalSection(&c->mu);
    return len;
}

int ddz_client_res_count(DdzClient* c)
{
    int v;
    if (!c) return 0;
    EnterCriticalSection(&c->mu);
    v = c->ready_res_count;
    LeaveCriticalSection(&c->mu);
    return v;
}

int ddz_client_res_key_at(DdzClient* c, int idx,
                          char* key_out, int key_cap,
                          char* path_out, int path_cap)
{
    if (!c) return 0;
    if (key_out && key_cap > 0) key_out[0] = '\0';
    if (path_out && path_cap > 0) path_out[0] = '\0';
    EnterCriticalSection(&c->mu);
    if (idx < 0 || idx >= c->ready_res_count) {
        LeaveCriticalSection(&c->mu);
        return 0;
    }
    if (key_out && key_cap > 0) {
        snprintf(key_out, (size_t)key_cap, "%s", c->ready_res[idx].key);
    }
    if (path_out && path_cap > 0) {
        snprintf(path_out, (size_t)path_cap, "%s", c->ready_res[idx].path);
    }
    LeaveCriticalSection(&c->mu);
    return 1;
}

int ddz_client_set_cache_dir(DdzClient* c, const char* dir)
{
    char tmp[DDZ_RES_PATH_MAX];
    if (!c) return -1;
    if (!dir || !dir[0]) {
        if (ddz_res_default_cache_dir(tmp, (int)sizeof(tmp)) <= 0) return -1;
    } else {
        if (strlen(dir) >= (size_t)DDZ_RES_PATH_MAX) return -1;
        snprintf(tmp, sizeof(tmp), "%s", dir);
    }
    EnterCriticalSection(&c->mu);
    snprintf(c->cache_dir, sizeof(c->cache_dir), "%s", tmp);
    LeaveCriticalSection(&c->mu);
    return 0;
}

int ddz_client_set_user_id(DdzClient* c, const char* uid)
{
    const char* to_store;
    int is_conn = 0;
    int my_seat = -1;
    char nick_copy[DDZ_NICK_LEN];

    if (!c) return -1;
    if (!uid || !uid[0]) {
        to_store = "";
    } else {
        if (!ddz_user_id_is_valid(uid)) return -1;
        to_store = uid;
    }

    EnterCriticalSection(&c->mu);
    snprintf(c->local_user_id, sizeof(c->local_user_id), "%s", to_store);
    is_conn = c->connected;
    my_seat = c->my_seat;
    snprintf(nick_copy, sizeof(nick_copy), "%s",
             c->connect_nick[0] ? c->connect_nick : "player");
    {
        char prof_buf[256];
        int prof_len = 0;
        if (is_conn && my_seat >= 0 && my_seat < DDZ_NUM_SEATS) {
            prof_len = ddz_profile_format(to_store, nick_copy, prof_buf, (int)sizeof(prof_buf));
            if (prof_len > 0) {
                ddz_sha256_bytes_hex((const unsigned char*)prof_buf, (size_t)prof_len,
                                     c->pending_own_profile_sha256);
            }
        }
        LeaveCriticalSection(&c->mu);

        if (is_conn && my_seat >= 0 && my_seat < DDZ_NUM_SEATS && prof_len > 0) {
            char prof_key[DDZ_RES_KEY_LEN];
            snprintf(prof_key, sizeof(prof_key), "seat.%d.profile", my_seat);
            return send_res_put(c, prof_key, (const unsigned char*)prof_buf, prof_len);
        }
    }
    return 0;
}

int ddz_client_seat_user_id(DdzClient* c, int seat, char* out, int cap)
{
    int len = 0;
    if (!c || !out || cap <= 0 || seat < 0 || seat >= DDZ_NUM_SEATS) return 0;
    out[0] = '\0';
    EnterCriticalSection(&c->mu);
    snprintf(out, (size_t)cap, "%s", c->seat_user_id[seat]);
    len = (int)strlen(out);
    LeaveCriticalSection(&c->mu);
    return len;
}

int ddz_client_msg_count(DdzClient* c)
{
    int n;
    if (!c) return ddz_messages_count();
    EnterCriticalSection(&c->mu);
    n = ddz_msg_catalog_count(&c->msg_catalog);
    LeaveCriticalSection(&c->mu);
    return n;
}

int ddz_client_msg_at(DdzClient* c, int idx, int* id_out, char* text_out, int text_cap)
{
    const char* txt = NULL;
    int ok;

    if (text_out && text_cap > 0) text_out[0] = '\0';
    if (!c) {
        const DdzPresetMessage* pm = ddz_messages_at(idx);
        if (!pm) return 0;
        if (id_out) *id_out = pm->id;
        if (text_out && text_cap > 0) {
            snprintf(text_out, (size_t)text_cap, "%s", pm->text ? pm->text : "");
        }
        return 1;
    }

    EnterCriticalSection(&c->mu);
    ok = ddz_msg_catalog_at(&c->msg_catalog, idx, id_out, &txt);
    if (ok && text_out && text_cap > 0) {
        snprintf(text_out, (size_t)text_cap, "%s", txt ? txt : "");
    }
    LeaveCriticalSection(&c->mu);
    return ok ? 1 : 0;
}

int ddz_client_msg_text(DdzClient* c, int msg_id, char* out, int cap)
{
    const char* txt;
    int len = 0;
    if (!out || cap <= 0) return 0;
    out[0] = '\0';
    if (!c) {
        txt = ddz_messages_text(msg_id);
        if (!txt) return 0;
        snprintf(out, (size_t)cap, "%s", txt);
        return (int)strlen(out);
    }
    EnterCriticalSection(&c->mu);
    txt = ddz_msg_catalog_text(&c->msg_catalog, msg_id);
    if (txt) {
        snprintf(out, (size_t)cap, "%s", txt);
        len = (int)strlen(out);
    }
    LeaveCriticalSection(&c->mu);
    return len;
}
