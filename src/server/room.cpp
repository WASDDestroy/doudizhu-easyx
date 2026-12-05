/* ============================================================================
 *  room.cpp —— 服务端事件循环：座位、连接、广播、bot 驱动
 *
 *  单线程 select。3 个连接，不需要锁，也不会在别的线程里碰游戏状态。
 *  bot 与真人的唯一差别是"谁产生这一手牌"，提交入口完全一样。
 *
 *  规范：docs/01-协议规范.md
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "tcp.h"
#include "avatar_codec.h"
#include "res_store.h"
#include "sha256.h"
#include "game.h"
#include "messages.h"
#include "ddz_server.h"
#include "ddz_bot.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#define DDZ_BOT_DELAY_MIN_MS     1000u
#define DDZ_BOT_DELAY_MAX_MS     5000u
#define DDZ_MAX_PENDING          8
#define DDZ_PENDING_TIMEOUT_MS   ((DWORD)DDZ_RES_STALL_TIMEOUT_MS)
#define DDZ_RES_TX_WINDOW_BYTES  65536
#define DDZ_RES_TX_RAW_CHUNK     2700  /* 2700 raw -> 3600 Base64 == DDZ_RES_CHUNK_B64_LEN */
#define DDZ_RES_TX_QUEUE_CAP     32
#define DDZ_PROFILE_MAX_BYTES    512

#define DDZ_PUT_KIND_AVATAR      0
#define DDZ_PUT_KIND_PROFILE     1

typedef struct {
    int            active;
    char           key[DDZ_RES_KEY_LEN];
    unsigned char* buf;
    size_t         size;
    size_t         offset;
    char           q[DDZ_RES_TX_QUEUE_CAP][DDZ_RES_KEY_LEN];
    int            q_head;
    int            q_count;
} DdzResTx;

typedef struct {
    int   active;
    int   kind;
    char  key[DDZ_RES_KEY_LEN];
    int   expected_size;
    char  expected_sha256[DDZ_RES_SHA256_HEX_LEN + 1];
    char* b64_buf;
    int   b64_len;
    int   b64_expected;
} DdzResRx;

typedef struct {
    NetConn* conn;
    DWORD    since;
    int      res_acked;
    int      res_ack_status;
    char     res_ack_manifest[DDZ_RES_SHA256_HEX_LEN + 1];
    DdzResTx tx;
} DdzPendingSlot;

struct DdzServer {
    DdzServerConfig   cfg;
    NetListener*      lst;
    NetUdp*           udp;
    NetConn*          conn[DDZ_NUM_SEATS];
    DdzPendingSlot    pending[DDZ_MAX_PENDING];
    char              nick[DDZ_NUM_SEATS][DDZ_NICK_LEN];
    int               joined[DDZ_NUM_SEATS];
    int               ready[DDZ_NUM_SEATS];
    int               is_bot[DDZ_NUM_SEATS];

    DdzResStore*      res_store;
    DdzMessageCatalog msg_catalog;
    int               res_policy;
    DdzResTx          seat_tx[DDZ_NUM_SEATS];
    DdzResRx          seat_rx[DDZ_NUM_SEATS];

    DdzGame*          game;
    DdzOutbox*        out;          /* 64KB，放堆上 */

    volatile int      running;
    volatile int      fill_bots_req;
    HANDLE            th;
    char              err[256];
    int               round_no;
    int               awaiting_rematch;
    unsigned          seed_used;

    int               bot_wait_active;
    int               bot_wait_seat;
    int               bot_wait_phase;
    DWORD             bot_wait_start;
    DWORD             bot_wait_ms;
    unsigned          bot_rng;

    DWORD             bid_timeout_ms;   /* 0 = 禁用 */
    DWORD             play_timeout_ms;  /* 0 = 禁用 */
    int               turn_timer_active;
    unsigned          turn_timer_seq;
    DWORD             turn_timer_start;
    DWORD             turn_timer_ms;
};

static char g_err[256] = "";

const char* ddz_server_last_error(void)
{
    return g_err;
}

static void set_err(const char* what)
{
    snprintf(g_err, sizeof(g_err), "%s", what);
}

/* ------------------------------------------------------------- 错误文案 */

static const char* err_text(int code)
{
    switch (code) {
    case DDZ_ERR_LINE_TOO_LONG:  return "LINE_TOO_LONG";
    case DDZ_ERR_BAD_COMMAND:    return "BAD_COMMAND";
    case DDZ_ERR_NOT_JOINED:     return "NOT_JOINED";
    case DDZ_ERR_NOT_YOUR_TURN:  return "NOT_YOUR_TURN";
    case DDZ_ERR_BAD_PHASE:      return "BAD_PHASE";
    case DDZ_ERR_ROOM_FULL:       return "ROOM_FULL";
    case DDZ_ERR_BAD_SEAT:        return "BAD_SEAT";
    case DDZ_ERR_ALREADY_JOINED:  return "ALREADY_JOINED";
    case DDZ_ERR_RES_REQUIRED:    return "RES_REQUIRED";
    case DDZ_ERR_RES_NOT_FOUND:   return "RES_NOT_FOUND";
    case DDZ_ERR_RES_INVALID:     return "RES_INVALID";
    case DDZ_ERR_RES_TOO_LARGE:   return "RES_TOO_LARGE";
    case DDZ_ERR_BAD_COMBO:       return "BAD_COMBO";
    case DDZ_ERR_CARD_NOT_OWNED:  return "CARD_NOT_OWNED";
    case DDZ_ERR_CANNOT_BEAT:     return "CANNOT_BEAT";
    case DDZ_ERR_MUST_BEAT:       return "MUST_BEAT";
    case DDZ_ERR_BAD_BID:         return "BAD_BID";
    case DDZ_ERR_BAD_MSG_ID:      return "BAD_MSG_ID";
    case DDZ_ERR_FORBIDDEN_SCOPE: return "FORBIDDEN_SCOPE";
    default:                      return "INTERNAL";
    }
}

/* --------------------------------------------------------------- 日志 */

static void vlog(DdzServer* s, const char* fmt, ...)
{
    va_list ap;
    if (!s->cfg.verbose) return;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    fflush(stdout);
}

/* ------------------------------------------------------------- 发送 */

static void deliver(DdzServer* s, int seat, const char* line)
{
    if (!s->conn[seat]) return;
    if (net_send_line(s->conn[seat], line) != 0) {
        /* 发不出去：交给下一轮 select 的事件处理去发现连接已死 */
    }
}

static void flush(DdzServer* s)
{
    int i, k;
    for (i = 0; i < s->out->n; ++i) {
        if (s->cfg.verbose) {
            char who[16];
            if (s->out->target[i] < 0) snprintf(who, sizeof(who), "all");
            else snprintf(who, sizeof(who), "%d", s->out->target[i]);
            printf("  out(%-3s) %s\n", who, s->out->line[i]);
            fflush(stdout);
        }
        if (s->out->target[i] < 0) {
            for (k = 0; k < DDZ_NUM_SEATS; ++k) {
                deliver(s, k, s->out->line[i]);
            }
        } else {
            k = s->out->target[i];
            if (k >= 0 && k < DDZ_NUM_SEATS) deliver(s, k, s->out->line[i]);
        }
    }
    outbox_reset(s->out);
}

static void send_err(DdzServer* s, int seat, int code)
{
    char buf[DDZ_LINE_MAX];
    snprintf(buf, sizeof(buf), "ERR %d %s", code, err_text(code));
    deliver(s, seat, buf);
}

static void broadcast(DdzServer* s, const char* fmt, ...)
{
    char buf[DDZ_LINE_MAX];
    va_list ap;
    int k;

    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    for (k = 0; k < DDZ_NUM_SEATS; ++k) deliver(s, k, buf);
}

static void broadcast_except(DdzServer* s, int exclude_seat, const char* fmt, ...)
{
    char buf[DDZ_LINE_MAX];
    va_list ap;
    int k;

    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    for (k = 0; k < DDZ_NUM_SEATS; ++k) {
        if (k != exclude_seat) deliver(s, k, buf);
    }
}

/* ----------------------------------------------------------- 资源通道与缓存 */

static void send_conn_err(NetConn* c, int code)
{
    char buf[DDZ_LINE_MAX];
    if (!c) return;
    snprintf(buf, sizeof(buf), "ERR %d %s", code, err_text(code));
    net_send_line(c, buf);
}

static void res_tx_clear(DdzResTx* tx)
{
    if (!tx) return;
    free(tx->buf);
    memset(tx, 0, sizeof(*tx));
}

static void res_rx_clear(DdzResRx* rx)
{
    if (!rx) return;
    free(rx->b64_buf);
    memset(rx, 0, sizeof(*rx));
}

static void seat_avatar_key(int seat, char out[DDZ_RES_KEY_LEN])
{
    snprintf(out, DDZ_RES_KEY_LEN, "seat.%d.avatar", seat);
}

static void seat_profile_key(int seat, char out[DDZ_RES_KEY_LEN])
{
    snprintf(out, DDZ_RES_KEY_LEN, "seat.%d.profile", seat);
}

static int set_seat_default_avatar_res(DdzServer* s, int seat)
{
    char key[DDZ_RES_KEY_LEN];
    if (!s || !s->res_store || seat < 0 || seat >= DDZ_NUM_SEATS) return -1;
    seat_avatar_key(seat, key);
    return ddz_res_store_set_dynamic(
        s->res_store, key, "bmp",
        (const unsigned char*)DDZ_AVATAR_NONE_MAGIC,
        DDZ_AVATAR_NONE_MAGIC_LEN);
}

static int set_seat_profile_res(DdzServer* s, int seat, const char* user_id, const char* nick)
{
    char key[DDZ_RES_KEY_LEN];
    char prof[256];
    int plen;
    if (!s || !s->res_store || seat < 0 || seat >= DDZ_NUM_SEATS) return -1;
    seat_profile_key(seat, key);
    plen = ddz_profile_format(user_id, nick, prof, (int)sizeof(prof));
    if (plen <= 0) {
        plen = ddz_profile_format("", "-", prof, (int)sizeof(prof));
        if (plen <= 0) return -1;
    }
    return ddz_res_store_set_dynamic(
        s->res_store, key, "profile",
        (const unsigned char*)prof, plen);
}

static void deliver_res_notify_entry(DdzServer* s, int dst_seat, const DdzResEntry* e)
{
    char line[DDZ_LINE_MAX];
    if (!s || !e || dst_seat < 0 || dst_seat >= DDZ_NUM_SEATS || !s->conn[dst_seat]) return;
    snprintf(line, sizeof(line), "RES_NOTIFY %s %s %s %llu %s",
             e->key, e->type, ddz_res_scope_to_str(e->scope),
             (unsigned long long)e->size, e->sha256);
    deliver(s, dst_seat, line);
}

static void deliver_seat_dynamic_notifies(DdzServer* s, int dst_seat, int src_seat)
{
    char akey[DDZ_RES_KEY_LEN];
    char pkey[DDZ_RES_KEY_LEN];
    const DdzResEntry* e;
    if (!s || !s->res_store) return;
    seat_avatar_key(src_seat, akey);
    seat_profile_key(src_seat, pkey);
    e = ddz_res_store_find(s->res_store, akey);
    if (e) deliver_res_notify_entry(s, dst_seat, e);
    e = ddz_res_store_find(s->res_store, pkey);
    if (e) deliver_res_notify_entry(s, dst_seat, e);
}

static void broadcast_res_notify_entry(DdzServer* s, const DdzResEntry* e)
{
    int k;
    if (!s || !e) return;
    for (k = 0; k < DDZ_NUM_SEATS; ++k) {
        deliver_res_notify_entry(s, k, e);
    }
}

static void broadcast_seat_dynamic_notifies(DdzServer* s, int src_seat)
{
    int k;
    for (k = 0; k < DDZ_NUM_SEATS; ++k) {
        deliver_seat_dynamic_notifies(s, k, src_seat);
    }
}

static void send_res_manifest(DdzServer* s, NetConn* c)
{
    char line[DDZ_LINE_MAX];
    const char* policy_str;
    const char* manifest_sha;
    int theme_count = 0;
    uint64_t theme_bytes = 0;
    int total_entries;
    int i;

    if (!s || !c || !s->res_store) return;

    policy_str = ddz_res_policy_to_str(s->res_policy);
    if (s->res_policy == DDZ_RES_POLICY_NONE) {
        manifest_sha = "-";
        theme_count = 0;
        theme_bytes = 0u;
    } else {
        manifest_sha = ddz_res_store_manifest_sha256(s->res_store);
        ddz_res_store_theme_totals(s->res_store, &theme_count, &theme_bytes);
    }

    snprintf(line, sizeof(line), "RES_POLICY %s %s %d %llu",
             policy_str, manifest_sha, theme_count, (unsigned long long)theme_bytes);
    net_send_line(c, line);

    total_entries = ddz_res_store_count(s->res_store);
    for (i = 0; i < total_entries; ++i) {
        const DdzResEntry* e = ddz_res_store_at(s->res_store, i);
        if (!e) continue;
        if (e->scope == DDZ_RES_SCOPE_THEME && s->res_policy == DDZ_RES_POLICY_NONE) {
            continue;
        }
        snprintf(line, sizeof(line), "RES_ITEM %s %s %s %llu %s",
                 e->key, e->type, ddz_res_scope_to_str(e->scope),
                 (unsigned long long)e->size, e->sha256);
        net_send_line(c, line);
    }

    net_send_line(c, "RES_MANIFEST_END");
}

static int res_tx_begin_key(DdzServer* s, NetConn* c, DdzResTx* tx, const char* key)
{
    const DdzResEntry* e;
    unsigned char* copy = NULL;
    char line[DDZ_LINE_MAX];

    if (!s || !c || !tx || !key || !s->res_store) return -1;

    e = ddz_res_store_find(s->res_store, key);
    if (!e || (s->res_policy == DDZ_RES_POLICY_NONE && e->scope == DDZ_RES_SCOPE_THEME)) {
        send_conn_err(c, DDZ_ERR_RES_NOT_FOUND);
        return 0;
    }

    if (e->size > 0u) {
        copy = (unsigned char*)malloc((size_t)e->size);
        if (!copy) {
            send_conn_err(c, DDZ_ERR_INTERNAL);
            return 0;
        }
        memcpy(copy, e->data, (size_t)e->size);
    }

    free(tx->buf);
    tx->buf = copy;
    tx->size = (size_t)e->size;
    tx->offset = 0u;
    tx->active = 1;
    snprintf(tx->key, sizeof(tx->key), "%s", e->key);

    snprintf(line, sizeof(line), "RES_BEGIN %s %llu %s",
             e->key, (unsigned long long)e->size, e->sha256);
    if (net_send_line(c, line) != 0) {
        free(tx->buf);
        tx->buf = NULL;
        tx->active = 0;
        tx->size = 0u;
        tx->offset = 0u;
        tx->key[0] = '\0';
        return -1;
    }
    return 0;
}

static int pump_res_tx(DdzServer* s, NetConn* c, DdzResTx* tx, DWORD* since_ptr)
{
    if (!s || !c || !tx) return 0;

    while (tx->active) {
        int before = net_out_pending_bytes(c);
        if (before > 0) {
            int rem = net_send_pending(c);
            if (rem < 0) return -1;
            if (rem < before && since_ptr) {
                *since_ptr = GetTickCount();
            }
        }
        if (net_out_pending_bytes(c) >= DDZ_RES_TX_WINDOW_BYTES) {
            break;
        }

        if (tx->offset < tx->size) {
            size_t left = tx->size - tx->offset;
            int chunk = (left > (size_t)DDZ_RES_TX_RAW_CHUNK) ? DDZ_RES_TX_RAW_CHUNK : (int)left;
            char b64[DDZ_RES_CHUNK_B64_LEN + 4];
            char line[DDZ_RES_LINE_MAX + 1];
            int blen;

            blen = ddz_b64_encode(tx->buf + tx->offset, chunk, b64, (int)sizeof(b64));
            if (blen < 0) {
                free(tx->buf);
                tx->buf = NULL;
                tx->active = 0;
                return -1;
            }
            snprintf(line, sizeof(line), "RES_DATA %s %s", tx->key, b64);
            if (net_send_line(c, line) != 0) {
                return -1;
            }
            tx->offset += (size_t)chunk;
            if (since_ptr) *since_ptr = GetTickCount();
        } else {
            char line[DDZ_LINE_MAX];
            snprintf(line, sizeof(line), "RES_END %s", tx->key);
            if (net_send_line(c, line) != 0) {
                return -1;
            }
            free(tx->buf);
            tx->buf = NULL;
            tx->size = 0u;
            tx->offset = 0u;
            tx->active = 0;
            tx->key[0] = '\0';
            if (since_ptr) *since_ptr = GetTickCount();

            while (!tx->active && tx->q_count > 0) {
                char next_key[DDZ_RES_KEY_LEN];
                snprintf(next_key, sizeof(next_key), "%s", tx->q[tx->q_head]);
                tx->q_head = (tx->q_head + 1) % DDZ_RES_TX_QUEUE_CAP;
                --tx->q_count;
                if (res_tx_begin_key(s, c, tx, next_key) != 0) {
                    return -1;
                }
                if (since_ptr) *since_ptr = GetTickCount();
            }
        }
    }
    return 0;
}

static int is_res_put_data_line(const char* line)
{
    const char* p = line;
    if (!p) return 0;
    while (*p == ' ' || *p == '\t') ++p;
    if (strncmp(p, "RES_PUT_DATA", 12) != 0) return 0;
    return (p[12] == ' ' || p[12] == '\t' || p[12] == '\0') ? 1 : 0;
}

/* ------------------------------------------------------------- 解析 */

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

/* 严格解析整数：整个 token 必须是十进制数 */
static int parse_int(const char* tok, int* out)
{
    char* end = NULL;
    long v;
    if (!tok || !*tok) return 0;
    v = strtol(tok, &end, 10);
    if (!end || *end != '\0') return 0;
    *out = (int)v;
    return 1;
}

/* 严格解析 64 位整数：返回 1=成功，0=非数字，-1=溢出 */
static int parse_i64_strict(const char* tok, int64_t* out)
{
    int neg = 0;
    int64_t v = 0;
    const char* p;
    if (!tok || !*tok) return 0;
    p = tok;
    if (*p == '-') {
        neg = 1;
        ++p;
        if (!*p) return 0;
    }
    while (*p) {
        if (*p < '0' || *p > '9') return 0;
        if (v > (INT64_MAX - 9) / 10) return -1;
        v = v * 10 + (int64_t)(*p - '0');
        ++p;
    }
    *out = neg ? -v : v;
    return 1;
}

static int handle_res_get_cmd(DdzServer* s, NetConn* c, DdzResTx* tx,
                              DWORD* since_ptr, char* p)
{
    char* key = next_tok(&p);
    if (!key || !*key || next_tok(&p) != NULL) {
        send_conn_err(c, DDZ_ERR_BAD_COMMAND);
        return 0;
    }
    if (!ddz_res_key_is_valid(key)) {
        send_conn_err(c, DDZ_ERR_RES_INVALID);
        return 0;
    }
    if (since_ptr) *since_ptr = GetTickCount();

    if (tx->active) {
        if (tx->q_count >= DDZ_RES_TX_QUEUE_CAP) {
            send_conn_err(c, DDZ_ERR_INTERNAL);
            return 0;
        }
        {
            int tail = (tx->q_head + tx->q_count) % DDZ_RES_TX_QUEUE_CAP;
            snprintf(tx->q[tail], DDZ_RES_KEY_LEN, "%s", key);
            ++tx->q_count;
        }
        return 0;
    }

    if (res_tx_begin_key(s, c, tx, key) != 0) {
        return -1;
    }
    if (tx->active) {
        if (pump_res_tx(s, c, tx, since_ptr) != 0) {
            return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------ 牌局驱动 */

static void drive_bots(DdzServer* s);
static void sync_turn_timer(DdzServer* s);
static void drive_turn_timeout(DdzServer* s);

static void reset_ready(DdzServer* s)
{
    int i;
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        s->ready[i] = s->is_bot[i] ? 1 : 0;
    }
}

static unsigned bot_rng_next(unsigned* st)
{
    unsigned x = *st;
    if (x == 0) x = 2463534242u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

static void clear_bot_wait(DdzServer* s)
{
    if (!s) return;
    s->bot_wait_active = 0;
    s->bot_wait_seat   = -1;
    s->bot_wait_phase  = DDZ_PHASE_WAITING;
    s->bot_wait_start  = 0;
    s->bot_wait_ms     = 0;
}

static void schedule_bot_wait(DdzServer* s, int seat, int phase)
{
    DWORD span = DDZ_BOT_DELAY_MAX_MS - DDZ_BOT_DELAY_MIN_MS + 1u;
    if (!s) return;
    s->bot_wait_active = 1;
    s->bot_wait_seat   = seat;
    s->bot_wait_phase  = phase;
    s->bot_wait_start  = GetTickCount();
    s->bot_wait_ms     = DDZ_BOT_DELAY_MIN_MS + (DWORD)(bot_rng_next(&s->bot_rng) % span);
    vlog(s, "[bot] seat %d waiting %u ms (phase=%d)", seat, (unsigned)s->bot_wait_ms, phase);
}

static void clear_turn_timer(DdzServer* s)
{
    if (!s) return;
    s->turn_timer_active = 0;
    s->turn_timer_seq    = 0u;
    s->turn_timer_start  = 0u;
    s->turn_timer_ms     = 0u;
}

static DWORD turn_timeout_limit_ms(const DdzServer* s, int phase)
{
    if (!s) return 0u;
    if (phase == DDZ_PHASE_BIDDING) return s->bid_timeout_ms;
    if (phase == DDZ_PHASE_PLAYING) return s->play_timeout_ms;
    return 0u;
}

static void sync_turn_timer(DdzServer* s)
{
    int ph, t;
    DWORD limit_ms;
    unsigned seq;

    if (!s || !s->game) return;
    ph = game_phase(s->game);
    t  = game_turn(s->game);

    if ((ph != DDZ_PHASE_BIDDING && ph != DDZ_PHASE_PLAYING) ||
        t < 0 || t >= DDZ_NUM_SEATS || s->is_bot[t]) {
        clear_turn_timer(s);
        return;
    }

    limit_ms = turn_timeout_limit_ms(s, ph);
    if (limit_ms == 0u) {
        clear_turn_timer(s);
        return;
    }

    seq = game_turn_seq(s->game);
    if (!s->turn_timer_active || s->turn_timer_seq != seq) {
        s->turn_timer_active = 1;
        s->turn_timer_seq    = seq;
        s->turn_timer_start  = GetTickCount();
        s->turn_timer_ms     = limit_ms;
        vlog(s, "[timer] seat %d armed %u ms (phase=%d, seq=%u)",
             t, (unsigned)limit_ms, ph, seq);
    }
}

static void check_start(DdzServer* s)
{
    int i;

    if (game_phase(s->game) != DDZ_PHASE_WAITING) return;

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (s->is_bot[i]) continue;
        if (!s->joined[i]) return;
        if (!s->ready[i]) return;
    }

    ++s->round_no;
    s->awaiting_rematch = 0;
    vlog(s, "[room] round %d start", s->round_no);
    game_start(s->game, s->out);
    flush(s);
    clear_bot_wait(s);
    sync_turn_timer(s);
}

static void after_action(DdzServer* s)
{
    if (game_phase(s->game) == DDZ_PHASE_OVER) {
        printf("[game] round %d over: side=%d winner_seat=%d base=%d mult=%d\n",
                    s->round_no, game_win_side(s->game), game_win_seat(s->game),
                    game_base(s->game), game_mult(s->game));
        fflush(stdout);

        /* 一局结束：回到 WAITING，人类需要重新 READY（bot 始终就绪） */
        clear_bot_wait(s);
        clear_turn_timer(s);
        reset_ready(s);
        game_abort(s->game);
        s->awaiting_rematch = 1;
    }
}

static void drive_bots(DdzServer* s)
{
    int ph, t;
    int rc;

    ph = game_phase(s->game);
    t  = game_turn(s->game);

    if ((ph != DDZ_PHASE_BIDDING && ph != DDZ_PHASE_PLAYING) ||
        t < 0 || t >= DDZ_NUM_SEATS || !s->is_bot[t]) {
        clear_bot_wait(s);
        return;
    }

    if (!s->bot_wait_active || s->bot_wait_seat != t || s->bot_wait_phase != ph) {
        schedule_bot_wait(s, t, ph);
        return;
    }

    if ((DWORD)(GetTickCount() - s->bot_wait_start) < s->bot_wait_ms) {
        return;
    }

    /* 先清除计时器，再执行动作：若重发牌或定地主后仍轮到该 bot，会重新计时 */
    clear_bot_wait(s);

    if (ph == DDZ_PHASE_BIDDING) {
        DdzBotView v;
        int is_last = (game_bids_made(s->game) == DDZ_NUM_SEATS - 1);
        int score;

        game_bot_view(s->game, t, &v);
        score = ddz_bot_bid(&v, game_top_bid(s->game), is_last);
        rc = game_bid(s->game, t, score, s->out);
        if (rc != 0) return;
        flush(s);
    } else if (ph == DDZ_PHASE_PLAYING) {
        DdzBotView v;
        int cards[DDZ_MAX_HAND];
        int n;

        game_bot_view(s->game, t, &v);
        n = ddz_bot_decide(&v, cards, DDZ_MAX_HAND);

        if (n > 0) {
            rc = game_play(s->game, t, cards, n, s->out);
        } else {
            rc = game_pass(s->game, t, s->out);
        }

        if (rc != 0) {
            /* bot 的决策被规则拒绝：兜底过牌。首出时过牌也会失败，直接返回。 */
            rc = game_pass(s->game, t, s->out);
            if (rc != 0) return;
        }
        flush(s);
    }

    after_action(s);

    ph = game_phase(s->game);
    t  = game_turn(s->game);
    if ((ph == DDZ_PHASE_BIDDING || ph == DDZ_PHASE_PLAYING) &&
        t >= 0 && t < DDZ_NUM_SEATS && s->is_bot[t]) {
        schedule_bot_wait(s, t, ph);
    }
    sync_turn_timer(s);
}

static void drive_turn_timeout(DdzServer* s)
{
    int ph, t, rc;

    sync_turn_timer(s);
    if (!s || !s->turn_timer_active) return;
    if ((DWORD)(GetTickCount() - s->turn_timer_start) < s->turn_timer_ms) return;

    ph = game_phase(s->game);
    t  = game_turn(s->game);
    clear_turn_timer(s);

    if (t < 0 || t >= DDZ_NUM_SEATS || s->is_bot[t]) return;

    if (ph == DDZ_PHASE_BIDDING) {
        vlog(s, "[timeout] seat %d bid timeout -> auto bid 0", t);
        rc = game_bid(s->game, t, 0, s->out);
        if (rc != 0) return;
        flush(s);
        after_action(s);
    } else if (ph == DDZ_PHASE_PLAYING) {
        vlog(s, "[timeout] seat %d play timeout -> auto pass", t);
        rc = game_timeout_pass(s->game, t, s->out);
        if (rc != 0) return;
        flush(s);
        after_action(s);
    } else {
        return;
    }

    drive_bots(s);
    sync_turn_timer(s);
}

/* ------------------------------------------------------------ 连接管理 */

static void on_disconnect(DdzServer* s, int seat);
static void check_start(DdzServer* s);

static void format_room_line(DdzServer* s, char* buf, int cap)
{
    int i;
    int occupied = 0;
    int bots = 0;
    const char* host_nick = "-";

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (s->is_bot[i]) {
            ++bots;
            ++occupied;
        } else if (s->joined[i]) {
            ++occupied;
            if (strcmp(host_nick, "-") == 0 && s->nick[i][0] != '\0') {
                host_nick = s->nick[i];
            }
        }
    }

    snprintf(buf, (size_t)cap, "ROOM %d %d %d %d %d %d %s %s",
             DDZ_PROTOCOL_VERSION, s->cfg.port, game_phase(s->game),
             occupied, DDZ_NUM_SEATS, bots, host_nick,
             ddz_res_policy_to_str(s->res_policy));
}

static void close_pending(DdzServer* s, int slot)
{
    if (!s || slot < 0 || slot >= DDZ_MAX_PENDING) return;
    res_tx_clear(&s->pending[slot].tx);
    if (s->pending[slot].conn) {
        net_close(s->pending[slot].conn);
        s->pending[slot].conn = NULL;
    }
    s->pending[slot].since = 0u;
    s->pending[slot].res_acked = 0;
    s->pending[slot].res_ack_status = DDZ_RES_ACK_SKIP;
    s->pending[slot].res_ack_manifest[0] = '\0';
}

static void send_pending_err(NetConn* c, int code)
{
    send_conn_err(c, code);
}

static void accept_new(DdzServer* s)
{
    NetConn* c;
    int slot = -1, i;

    c = net_accept(s->lst);
    if (!c) return;

    for (i = 0; i < DDZ_MAX_PENDING; ++i) {
        if (!s->pending[i].conn) { slot = i; break; }
    }
    if (slot < 0) {
        net_send_line(c, "ERR 1010 ROOM_FULL");
        net_send_pending(c);
        net_close(c);
        return;
    }

    memset(&s->pending[slot], 0, sizeof(s->pending[slot]));
    s->pending[slot].conn = c;
    s->pending[slot].since = GetTickCount();
    vlog(s, "[room] pending slot %d connected", slot);
}

static void on_disconnect(DdzServer* s, int seat)
{
    int was_joined = s->joined[seat];
    char akey[DDZ_RES_KEY_LEN];
    char pkey[DDZ_RES_KEY_LEN];

    if (s->conn[seat]) {
        net_close(s->conn[seat]);
        s->conn[seat] = NULL;
    }
    s->joined[seat] = 0;
    s->ready[seat] = 0;
    s->nick[seat][0] = '\0';
    res_tx_clear(&s->seat_tx[seat]);
    res_rx_clear(&s->seat_rx[seat]);

    seat_avatar_key(seat, akey);
    seat_profile_key(seat, pkey);
    ddz_res_store_remove_dynamic(s->res_store, akey);
    ddz_res_store_remove_dynamic(s->res_store, pkey);

    vlog(s, "[room] seat %d disconnected", seat);

    if (was_joined) {
        broadcast(s, "SEAT_LEAVE %d", seat);
        broadcast(s, "RES_NOTIFY %s bmp DYNAMIC 0 -", akey);
        broadcast(s, "RES_NOTIFY %s profile DYNAMIC 0 -", pkey);
    }

    if (game_phase(s->game) != DDZ_PHASE_WAITING) {
        clear_bot_wait(s);
        clear_turn_timer(s);
        game_abort(s->game);
        reset_ready(s);
        s->awaiting_rematch = 0;
        broadcast(s, "INFO aborted: player left");
    }
    {
        int k;
        int any_human = 0;
        for (k = 0; k < DDZ_NUM_SEATS; ++k) {
            if (s->joined[k]) {
                any_human = 1;
                break;
            }
        }
        if (!any_human) {
            s->awaiting_rematch = 0;
        }
    }
    flush(s);
}

/* ------------------------------------------------------------ 命令处理 */

static void handle_line(DdzServer* s, int seat, char* line)
{
    char* p = line;
    char* cmd;

    cmd = next_tok(&p);
    if (!cmd) return;

    vlog(s, "  C%d->   %s", seat, cmd);

    if (strcmp(cmd, "JOIN") == 0) {
        char* nick = next_tok(&p);
        if (!nick || !*nick) { send_err(s, seat, DDZ_ERR_BAD_COMMAND); return; }
        if (s->joined[seat]) { send_err(s, seat, DDZ_ERR_ALREADY_JOINED); return; }

        strncpy(s->nick[seat], nick, DDZ_NICK_LEN - 1);
        s->nick[seat][DDZ_NICK_LEN - 1] = '\0';
        s->joined[seat] = 1;
        res_rx_clear(&s->seat_rx[seat]);
        set_seat_default_avatar_res(s, seat);
        set_seat_profile_res(s, seat, "", s->nick[seat]);

        {
            char buf[DDZ_LINE_MAX];
            int k;
            snprintf(buf, sizeof(buf), "HELLO %d %d", DDZ_PROTOCOL_VERSION, seat);
            deliver(s, seat, buf);
            for (k = 0; k < DDZ_NUM_SEATS; ++k) {
                if (k != seat && (s->joined[k] || s->is_bot[k])) {
                    snprintf(buf, sizeof(buf), "SEAT %d %s", k, s->nick[k]);
                    deliver(s, seat, buf);
                    deliver_seat_dynamic_notifies(s, seat, k);
                }
            }
        }
        broadcast(s, "SEAT %d %s", seat, s->nick[seat]);
        broadcast_seat_dynamic_notifies(s, seat);
        check_start(s);
        return;
    }

    if (strcmp(cmd, "PING") == 0) {
        deliver(s, seat, "PONG");
        return;
    }

    if (strcmp(cmd, "PROBE") == 0) {
        char buf[DDZ_LINE_MAX];
        format_room_line(s, buf, sizeof(buf));
        deliver(s, seat, buf);
        return;
    }

    if (strcmp(cmd, "RES_HELLO") == 0) {
        if (next_tok(&p) != NULL) { send_err(s, seat, DDZ_ERR_BAD_COMMAND); return; }
        send_res_manifest(s, s->conn[seat]);
        return;
    }

    if (strcmp(cmd, "RES_GET") == 0) {
        if (handle_res_get_cmd(s, s->conn[seat], &s->seat_tx[seat], NULL, p) != 0) {
            on_disconnect(s, seat);
        }
        return;
    }

    if (!s->joined[seat]) {
        send_err(s, seat, DDZ_ERR_NOT_JOINED);
        return;
    }

    if (strcmp(cmd, "RES_ACK") == 0) {
        send_err(s, seat, DDZ_ERR_BAD_PHASE);
        return;
    }

    if (strcmp(cmd, "QUIT") == 0) {
        on_disconnect(s, seat);
        return;
    }

    if (strcmp(cmd, "READY") == 0) {
        int was_ready;
        if (game_phase(s->game) != DDZ_PHASE_WAITING) {
            send_err(s, seat, DDZ_ERR_BAD_PHASE);
            return;
        }
        was_ready = s->ready[seat];
        s->ready[seat] = 1;
        if (s->awaiting_rematch && !was_ready) {
            const char* who = s->nick[seat][0] ? s->nick[seat] : "-";
            vlog(s, "[room] seat %d (%s) requested rematch", seat, who);
            broadcast_except(s, seat, "REMATCH_REQ %d %s", seat, who);
        }
        check_start(s);
        return;
    }

    if (strcmp(cmd, "BID") == 0) {
        char* tok = next_tok(&p);
        int v, rc;
        if (!parse_int(tok, &v)) { send_err(s, seat, DDZ_ERR_BAD_COMMAND); return; }
        rc = game_bid(s->game, seat, v, s->out);
        if (rc != 0) { send_err(s, seat, rc); return; }
        flush(s);
        drive_bots(s);
        sync_turn_timer(s);
        return;
    }

    if (strcmp(cmd, "PLAY") == 0) {
        int cards[DDZ_MAX_HAND];
        int n = 0, rc;
        char* tok;

        while ((tok = next_tok(&p)) != NULL) {
            int v;
            if (n >= DDZ_MAX_HAND) { n = -1; break; }
            if (!parse_int(tok, &v)) { n = -1; break; }
            cards[n++] = v;
        }
        if (n <= 0) { send_err(s, seat, DDZ_ERR_BAD_COMMAND); return; }

        rc = game_play(s->game, seat, cards, n, s->out);
        if (rc != 0) { send_err(s, seat, rc); return; }
        flush(s);
        after_action(s);
        drive_bots(s);
        sync_turn_timer(s);
        return;
    }

    if (strcmp(cmd, "PASS") == 0) {
        int rc = game_pass(s->game, seat, s->out);
        if (rc != 0) { send_err(s, seat, rc); return; }
        flush(s);
        drive_bots(s);
        sync_turn_timer(s);
        return;
    }

    if (strcmp(cmd, "SYNC") == 0) {
        char buf[DDZ_LINE_MAX];
        char hbuf[DDZ_LINE_MAX];
        game_state_line(s->game, buf, sizeof(buf));
        deliver(s, seat, buf);
        game_hand_line(s->game, seat, hbuf, sizeof(hbuf));
        deliver(s, seat, hbuf);
        return;
    }

    if (strcmp(cmd, "RES_PUT_BEGIN") == 0) {
        char* key = next_tok(&p);
        char* size_tok = next_tok(&p);
        char* sha_tok = next_tok(&p);
        char own_avatar[DDZ_RES_KEY_LEN];
        char own_profile[DDZ_RES_KEY_LEN];
        int kind = DDZ_PUT_KIND_AVATAR;
        int max_size = 0;
        int64_t size_val = 0;
        int parsed_rc;
        int b64_exp = 0;
        char* b64_buf = NULL;
        DdzResRx* rx = &s->seat_rx[seat];

        if (!key || !size_tok || !sha_tok || next_tok(&p) != NULL) {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }

        seat_avatar_key(seat, own_avatar);
        seat_profile_key(seat, own_profile);
        if (strcmp(key, own_avatar) == 0) {
            kind = DDZ_PUT_KIND_AVATAR;
            max_size = DDZ_AVATAR_MAX_RAW_BYTES;
        } else if (strcmp(key, own_profile) == 0) {
            kind = DDZ_PUT_KIND_PROFILE;
            max_size = DDZ_PROFILE_MAX_BYTES;
        } else {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_RES_INVALID);
            return;
        }

        parsed_rc = parse_i64_strict(size_tok, &size_val);
        if (parsed_rc == 0) {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }
        if (parsed_rc < 0) {
            res_rx_clear(rx);
            send_err(s, seat, (size_tok[0] == '-') ? DDZ_ERR_RES_INVALID : DDZ_ERR_RES_TOO_LARGE);
            return;
        }
        if (size_val < 0) {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_RES_INVALID);
            return;
        }
        if (size_val > (int64_t)max_size || size_val > (int64_t)DDZ_RES_MAX_FILE_BYTES) {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_RES_TOO_LARGE);
            return;
        }

        if (size_val == 0) {
            if (strcmp(sha_tok, "-") != 0) {
                res_rx_clear(rx);
                send_err(s, seat, DDZ_ERR_RES_INVALID);
                return;
            }
        } else {
            if (!ddz_sha256_is_valid_hex(sha_tok)) {
                res_rx_clear(rx);
                send_err(s, seat, DDZ_ERR_RES_INVALID);
                return;
            }
            b64_exp = ddz_b64_encoded_len((int)size_val);
            if (b64_exp <= 0) {
                res_rx_clear(rx);
                send_err(s, seat, DDZ_ERR_RES_INVALID);
                return;
            }
            b64_buf = (char*)malloc((size_t)b64_exp + 1u);
            if (!b64_buf) {
                res_rx_clear(rx);
                send_err(s, seat, DDZ_ERR_INTERNAL);
                return;
            }
            b64_buf[0] = '\0';
        }

        res_rx_clear(rx);
        rx->active = 1;
        rx->kind = kind;
        snprintf(rx->key, sizeof(rx->key), "%s", key);
        rx->expected_size = (int)size_val;
        snprintf(rx->expected_sha256, sizeof(rx->expected_sha256), "%s", sha_tok);
        rx->b64_buf = b64_buf;
        rx->b64_len = 0;
        rx->b64_expected = b64_exp;
        return;
    }

    if (strcmp(cmd, "RES_PUT_DATA") == 0) {
        char* chunk = next_tok(&p);
        int clen;
        DdzResRx* rx = &s->seat_rx[seat];

        if (!chunk || !*chunk || next_tok(&p) != NULL) {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }
        if (!rx->active || rx->expected_size <= 0 || !rx->b64_buf) {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_RES_INVALID);
            return;
        }
        clen = (int)strlen(chunk);
        if (clen <= 0 || clen > DDZ_RES_CHUNK_B64_LEN ||
            !ddz_b64_is_valid_chunk(chunk, clen) ||
            rx->b64_len + clen > rx->b64_expected) {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_RES_INVALID);
            return;
        }
        memcpy(rx->b64_buf + rx->b64_len, chunk, (size_t)clen);
        rx->b64_len += clen;
        rx->b64_buf[rx->b64_len] = '\0';
        return;
    }

    if (strcmp(cmd, "RES_PUT_END") == 0) {
        DdzResRx* rx = &s->seat_rx[seat];
        const char* type_str;
        char key_copy[DDZ_RES_KEY_LEN];

        if (next_tok(&p) != NULL) {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }
        if (!rx->active) {
            send_err(s, seat, DDZ_ERR_RES_INVALID);
            return;
        }

        type_str = (rx->kind == DDZ_PUT_KIND_AVATAR) ? "bmp" : "profile";
        snprintf(key_copy, sizeof(key_copy), "%s", rx->key);

        if (rx->expected_size == 0) {
            if (rx->b64_len != 0) {
                res_rx_clear(rx);
                send_err(s, seat, DDZ_ERR_RES_INVALID);
                return;
            }
            res_rx_clear(rx);
            ddz_res_store_remove_dynamic(s->res_store, key_copy);
            vlog(s, "[room] seat %d cleared %s", seat, key_copy);
            broadcast(s, "RES_NOTIFY %s %s DYNAMIC 0 -", key_copy, type_str);
            return;
        }

        if (!rx->b64_buf || rx->b64_len != rx->b64_expected) {
            res_rx_clear(rx);
            send_err(s, seat, DDZ_ERR_RES_INVALID);
            return;
        }

        {
            unsigned char* raw = (unsigned char*)malloc((size_t)rx->expected_size);
            int dec_len;
            char actual_hex[DDZ_RES_SHA256_HEX_LEN + 1];
            char nick_parsed[DDZ_NICK_LEN];
            int have_nick = 0;

            if (!raw) {
                res_rx_clear(rx);
                send_err(s, seat, DDZ_ERR_INTERNAL);
                return;
            }

            dec_len = ddz_b64_decode(rx->b64_buf, rx->b64_len, raw, rx->expected_size);
            if (dec_len != rx->expected_size) {
                free(raw);
                res_rx_clear(rx);
                send_err(s, seat, DDZ_ERR_RES_INVALID);
                return;
            }

            ddz_sha256_bytes_hex(raw, (size_t)dec_len, actual_hex);
            if (strcmp(actual_hex, rx->expected_sha256) != 0) {
                free(raw);
                res_rx_clear(rx);
                send_err(s, seat, DDZ_ERR_RES_INVALID);
                return;
            }

            if (rx->kind == DDZ_PUT_KIND_AVATAR) {
                int valid = ddz_avatar_is_magic_raw(raw, dec_len) ||
                            ddz_avatar_validate_bmp(raw, dec_len, NULL, NULL, NULL);
                if (!valid) {
                    free(raw);
                    res_rx_clear(rx);
                    send_err(s, seat, DDZ_ERR_RES_INVALID);
                    return;
                }
            } else {
                char uid_parsed[DDZ_USER_ID_LEN];
                nick_parsed[0] = '\0';
                if (ddz_profile_parse((const char*)raw, dec_len,
                                      uid_parsed, (int)sizeof(uid_parsed),
                                      nick_parsed, (int)sizeof(nick_parsed)) != 0) {
                    free(raw);
                    res_rx_clear(rx);
                    send_err(s, seat, DDZ_ERR_RES_INVALID);
                    return;
                }
                if (nick_parsed[0] != '\0') have_nick = 1;
            }

            if (ddz_res_store_set_dynamic(s->res_store, key_copy, type_str, raw, dec_len) != 0) {
                free(raw);
                res_rx_clear(rx);
                send_err(s, seat, DDZ_ERR_INTERNAL);
                return;
            }
            free(raw);
            res_rx_clear(rx);

            if (have_nick) {
                snprintf(s->nick[seat], DDZ_NICK_LEN, "%s", nick_parsed);
            }

            {
                const DdzResEntry* e = ddz_res_store_find(s->res_store, key_copy);
                vlog(s, "[room] seat %d updated %s (%d bytes)", seat, key_copy, dec_len);
                if (e) broadcast_res_notify_entry(s, e);
            }
        }
        return;
    }

    if (strcmp(cmd, "MSG") == 0) {
        char* id_tok = next_tok(&p);
        char* scope_tok = next_tok(&p);
        int msg_id = 0;
        int scope = DDZ_MSG_SCOPE_GLOBAL;
        int ph, landlord, k;
        char buf[DDZ_LINE_MAX];

        if (!parse_int(id_tok, &msg_id) || !scope_tok || next_tok(&p) != NULL) {
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }
        if (strcmp(scope_tok, "GLOBAL") == 0) {
            scope = DDZ_MSG_SCOPE_GLOBAL;
        } else if (strcmp(scope_tok, "FARMERS") == 0) {
            scope = DDZ_MSG_SCOPE_FARMERS;
        } else {
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }

        ph = game_phase(s->game);
        if (ph != DDZ_PHASE_BIDDING && ph != DDZ_PHASE_PLAYING) {
            send_err(s, seat, DDZ_ERR_BAD_PHASE);
            return;
        }
        if (!ddz_msg_catalog_is_valid_id(&s->msg_catalog, msg_id)) {
            send_err(s, seat, DDZ_ERR_BAD_MSG_ID);
            return;
        }

        landlord = game_landlord(s->game);
        if (scope == DDZ_MSG_SCOPE_FARMERS && (landlord < 0 || seat == landlord)) {
            send_err(s, seat, DDZ_ERR_FORBIDDEN_SCOPE);
            return;
        }

        snprintf(buf, sizeof(buf), "MSG %d %d %s",
                 seat, msg_id,
                 (scope == DDZ_MSG_SCOPE_FARMERS) ? "FARMERS" : "GLOBAL");
        vlog(s, "[msg] seat %d id=%d scope=%s", seat, msg_id, scope_tok);
        if (scope == DDZ_MSG_SCOPE_GLOBAL) {
            for (k = 0; k < DDZ_NUM_SEATS; ++k) {
                deliver(s, k, buf);
            }
        } else {
            for (k = 0; k < DDZ_NUM_SEATS; ++k) {
                if (k != landlord) {
                    deliver(s, k, buf);
                }
            }
        }
        return;
    }

    send_err(s, seat, DDZ_ERR_BAD_COMMAND);
}

static void handle_pending_line(DdzServer* s, int slot, char* line)
{
    NetConn* c = s->pending[slot].conn;
    char* p = line;
    char* cmd;

    if (!c) return;
    cmd = next_tok(&p);
    if (!cmd) return;

    vlog(s, "  P%d->   %s", slot, cmd);

    if (strcmp(cmd, "PROBE") == 0) {
        char buf[DDZ_LINE_MAX];
        format_room_line(s, buf, sizeof(buf));
        net_send_line(c, buf);
        net_send_pending(c);
        s->pending[slot].since = GetTickCount();
        return;
    }

    if (strcmp(cmd, "PING") == 0) {
        net_send_line(c, "PONG");
        s->pending[slot].since = GetTickCount();
        return;
    }

    if (strcmp(cmd, "QUIT") == 0) {
        close_pending(s, slot);
        return;
    }

    if (strcmp(cmd, "RES_HELLO") == 0) {
        if (next_tok(&p) != NULL) {
            send_pending_err(c, DDZ_ERR_BAD_COMMAND);
            return;
        }
        send_res_manifest(s, c);
        s->pending[slot].since = GetTickCount();
        return;
    }

    if (strcmp(cmd, "RES_GET") == 0) {
        if (handle_res_get_cmd(s, c, &s->pending[slot].tx, &s->pending[slot].since, p) != 0) {
            close_pending(s, slot);
        }
        return;
    }

    if (strcmp(cmd, "RES_ACK") == 0) {
        char* msha = next_tok(&p);
        char* st_tok = next_tok(&p);
        int ack_status = DDZ_RES_ACK_SKIP;

        if (!msha || !st_tok || next_tok(&p) != NULL) {
            send_pending_err(c, DDZ_ERR_BAD_COMMAND);
            return;
        }
        if (strcmp(msha, "-") != 0 && !ddz_sha256_is_valid_hex(msha)) {
            send_pending_err(c, DDZ_ERR_RES_INVALID);
            return;
        }
        if (strcmp(st_tok, "OK") == 0) {
            ack_status = DDZ_RES_ACK_OK;
        } else if (strcmp(st_tok, "PARTIAL") == 0) {
            ack_status = DDZ_RES_ACK_PARTIAL;
        } else if (strcmp(st_tok, "SKIP") == 0) {
            ack_status = DDZ_RES_ACK_SKIP;
        } else {
            send_pending_err(c, DDZ_ERR_BAD_COMMAND);
            return;
        }

        s->pending[slot].res_acked = 1;
        s->pending[slot].res_ack_status = ack_status;
        snprintf(s->pending[slot].res_ack_manifest,
                 sizeof(s->pending[slot].res_ack_manifest), "%s", msha);
        s->pending[slot].since = GetTickCount();
        return;
    }

    if (strcmp(cmd, "JOIN") == 0) {
        char* nick = next_tok(&p);
        int seat = -1;
        int i;

        if (!nick || !*nick) {
            send_pending_err(c, DDZ_ERR_BAD_COMMAND);
            return;
        }

        if (s->res_policy == DDZ_RES_POLICY_REQUIRED) {
            const char* cur_manifest = ddz_res_store_manifest_sha256(s->res_store);
            if (!s->pending[slot].res_acked ||
                s->pending[slot].res_ack_status != DDZ_RES_ACK_OK ||
                strcmp(s->pending[slot].res_ack_manifest, cur_manifest) != 0) {
                send_pending_err(c, DDZ_ERR_RES_REQUIRED);
                net_send_pending(c);
                close_pending(s, slot);
                return;
            }
        }

        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            if (!s->conn[i] && !s->is_bot[i]) { seat = i; break; }
        }
        if (seat < 0) {
            send_pending_err(c, DDZ_ERR_ROOM_FULL);
            net_send_pending(c);
            close_pending(s, slot);
            return;
        }

        res_tx_clear(&s->seat_tx[seat]);
        s->seat_tx[seat] = s->pending[slot].tx;
        memset(&s->pending[slot], 0, sizeof(s->pending[slot]));

        s->conn[seat] = c;
        s->joined[seat] = 1;
        s->ready[seat] = 0;
        strncpy(s->nick[seat], nick, DDZ_NICK_LEN - 1);
        s->nick[seat][DDZ_NICK_LEN - 1] = '\0';
        res_rx_clear(&s->seat_rx[seat]);
        set_seat_default_avatar_res(s, seat);
        set_seat_profile_res(s, seat, "", s->nick[seat]);

        vlog(s, "[room] seat %d joined (%s)", seat, s->nick[seat]);

        {
            char buf[DDZ_LINE_MAX];
            int k;
            snprintf(buf, sizeof(buf), "HELLO %d %d", DDZ_PROTOCOL_VERSION, seat);
            deliver(s, seat, buf);
            for (k = 0; k < DDZ_NUM_SEATS; ++k) {
                if (k != seat && (s->joined[k] || s->is_bot[k])) {
                    snprintf(buf, sizeof(buf), "SEAT %d %s", k, s->nick[k]);
                    deliver(s, seat, buf);
                    deliver_seat_dynamic_notifies(s, seat, k);
                }
            }
        }
        broadcast(s, "SEAT %d %s", seat, s->nick[seat]);
        broadcast_seat_dynamic_notifies(s, seat);
        check_start(s);
        return;
    }

    send_pending_err(c, DDZ_ERR_NOT_JOINED);
}

static void pump_pending(DdzServer* s, int slot)
{
    char line[DDZ_RES_LINE_MAX + 1];

    for (;;) {
        int r;

        if (!s->pending[slot].conn) return;

        r = net_recv_line(s->pending[slot].conn, line, (int)sizeof(line));
        if (r > 0) {
            s->pending[slot].since = GetTickCount();
            if (r > DDZ_LINE_MAX && !is_res_put_data_line(line)) {
                send_pending_err(s->pending[slot].conn, DDZ_ERR_LINE_TOO_LONG);
                net_send_pending(s->pending[slot].conn);
                close_pending(s, slot);
                return;
            }
            vlog(s, "  recv p%d: %s", slot, line);
            handle_pending_line(s, slot, line);
            if (!s->pending[slot].conn) return;
            continue;
        }
        if (r == 0) return;
        if (r == -3) {
            send_pending_err(s->pending[slot].conn, DDZ_ERR_LINE_TOO_LONG);
            net_send_pending(s->pending[slot].conn);
            close_pending(s, slot);
            return;
        }
        close_pending(s, slot);
        return;
    }
}

static void pump_udp(DdzServer* s)
{
    char buf[DDZ_LINE_MAX + 1];
    char ip[64];
    int port = 0;

    if (!s || !s->udp) return;

    while (net_udp_recv(s->udp, buf, sizeof(buf), ip, sizeof(ip), &port) > 0) {
        int n = (int)strlen(buf);
        char* p;
        char* cmd;

        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' ||
                         buf[n - 1] == ' ' || buf[n - 1] == '\t')) {
            buf[--n] = '\0';
        }
        p = buf;
        cmd = next_tok(&p);
        if (cmd && strcmp(cmd, "PROBE") == 0) {
            char reply[DDZ_LINE_MAX];
            format_room_line(s, reply, (int)sizeof(reply) - 2);
            strcat(reply, "\n");
            net_udp_send(s->udp, ip, port, reply, (int)strlen(reply));
        }
    }
}

static void pump_conn(DdzServer* s, int seat)
{
    char line[DDZ_RES_LINE_MAX + 1];

    for (;;) {
        int r;

        if (!s->conn[seat]) return;

        r = net_recv_line(s->conn[seat], line, (int)sizeof(line));
        if (r > 0) {
            if (r > DDZ_LINE_MAX && !is_res_put_data_line(line)) {
                send_err(s, seat, DDZ_ERR_LINE_TOO_LONG);
                net_send_pending(s->conn[seat]);
                on_disconnect(s, seat);
                return;
            }
            if (is_res_put_data_line(line)) {
                vlog(s, "  recv %d: RES_PUT_DATA (%d bytes)", seat, r);
            } else {
                vlog(s, "  recv %d: %s", seat, line);
            }
            handle_line(s, seat, line);
            if (!s->conn[seat]) return;
            continue;
        }
        if (r == 0) return;
        if (r == -3) {
            send_err(s, seat, DDZ_ERR_LINE_TOO_LONG);
            net_send_pending(s->conn[seat]);
            on_disconnect(s, seat);
            return;
        }
        on_disconnect(s, seat);
        return;
    }
}

/* ------------------------------------------------------------ 事件循环 */

static void step(DdzServer* s)
{
    fd_set rd, wr;
    struct timeval tv;
    SOCKET lh, uh;
    DWORD now;
    int i, j, rc;
    int has_buffered_in = 0;
    int has_tx_ready = 0;

    FD_ZERO(&rd);
    FD_ZERO(&wr);

    lh = (SOCKET)net_listener_handle(s->lst);
    if (lh != INVALID_SOCKET) FD_SET(lh, &rd);

    uh = (SOCKET)net_udp_handle(s->udp);
    if (uh != INVALID_SOCKET) FD_SET(uh, &rd);

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (!s->conn[i]) continue;
        if (net_has_input(s->conn[i])) has_buffered_in = 1;
        if (s->seat_tx[i].active &&
            net_out_pending_bytes(s->conn[i]) < DDZ_RES_TX_WINDOW_BYTES) {
            has_tx_ready = 1;
        }
        {
            intptr_t h = net_handle(s->conn[i]);
            if (h == (intptr_t)INVALID_SOCKET) continue;
            FD_SET((SOCKET)h, &rd);
            if (net_has_pending(s->conn[i]) || s->seat_tx[i].active) {
                FD_SET((SOCKET)h, &wr);
            }
        }
    }

    for (j = 0; j < DDZ_MAX_PENDING; ++j) {
        if (!s->pending[j].conn) continue;
        if (net_has_input(s->pending[j].conn)) has_buffered_in = 1;
        if (s->pending[j].tx.active &&
            net_out_pending_bytes(s->pending[j].conn) < DDZ_RES_TX_WINDOW_BYTES) {
            has_tx_ready = 1;
        }
        {
            intptr_t h = net_handle(s->pending[j].conn);
            if (h == (intptr_t)INVALID_SOCKET) continue;
            FD_SET((SOCKET)h, &rd);
            if (net_has_pending(s->pending[j].conn) || s->pending[j].tx.active) {
                FD_SET((SOCKET)h, &wr);
            }
        }
    }

    tv.tv_sec = 0;
    tv.tv_usec = (has_buffered_in || has_tx_ready) ? 0 : 10000;   /* 10ms：足够跟手，也不会空转烧 CPU */
    rc = select(0, &rd, &wr, NULL, &tv);

    if (rc >= 0) {
        if (rc > 0 && lh != INVALID_SOCKET && FD_ISSET(lh, &rd)) {
            accept_new(s);
        }
        if (rc > 0 && uh != INVALID_SOCKET && FD_ISSET(uh, &rd)) {
            pump_udp(s);
        }
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            intptr_t h;
            if (!s->conn[i]) continue;
            h = net_handle(s->conn[i]);
            if (h == (intptr_t)INVALID_SOCKET) continue;
            if ((rc > 0 && FD_ISSET((SOCKET)h, &rd)) || net_has_input(s->conn[i])) {
                pump_conn(s, i);
            }
        }
        for (j = 0; j < DDZ_MAX_PENDING; ++j) {
            intptr_t h;
            if (!s->pending[j].conn) continue;
            h = net_handle(s->pending[j].conn);
            if (h == (intptr_t)INVALID_SOCKET) continue;
            if ((rc > 0 && FD_ISSET((SOCKET)h, &rd)) || net_has_input(s->pending[j].conn)) {
                pump_pending(s, j);
            }
        }
    }

    now = GetTickCount();
    for (j = 0; j < DDZ_MAX_PENDING; ++j) {
        if (!s->pending[j].conn) continue;
        if (net_has_pending(s->pending[j].conn)) {
            int before = net_out_pending_bytes(s->pending[j].conn);
            int rem = net_send_pending(s->pending[j].conn);
            if (rem < 0) {
                close_pending(s, j);
                continue;
            }
            if (rem < before) {
                s->pending[j].since = now;
            }
        }
        if (s->pending[j].tx.active) {
            if (pump_res_tx(s, s->pending[j].conn, &s->pending[j].tx,
                            &s->pending[j].since) != 0) {
                close_pending(s, j);
                continue;
            }
        }
        if ((DWORD)(now - s->pending[j].since) >= DDZ_PENDING_TIMEOUT_MS) {
            close_pending(s, j);
        }
    }

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (!s->conn[i]) continue;
        if (net_has_pending(s->conn[i])) {
            if (net_send_pending(s->conn[i]) < 0) {
                on_disconnect(s, i);
                continue;
            }
        }
        if (s->seat_tx[i].active) {
            if (pump_res_tx(s, s->conn[i], &s->seat_tx[i], NULL) != 0) {
                on_disconnect(s, i);
                continue;
            }
        }
    }

    if (s->fill_bots_req) {
        s->fill_bots_req = 0;
        if (game_phase(s->game) == DDZ_PHASE_WAITING) {
            for (i = 0; i < DDZ_NUM_SEATS; ++i) {
                if (!s->is_bot[i] && !s->joined[i]) {
                    s->is_bot[i] = 1;
                    s->ready[i] = 1;
                    snprintf(s->nick[i], DDZ_NICK_LEN, "Bot%d", i + 1);
                    set_seat_default_avatar_res(s, i);
                    set_seat_profile_res(s, i, "", s->nick[i]);
                    broadcast(s, "SEAT %d %s", i, s->nick[i]);
                    broadcast_seat_dynamic_notifies(s, i);
                }
            }
        }
    }

    check_start(s);
    drive_bots(s);
    drive_turn_timeout(s);
}

/* ---------------------------------------------------------------- API */

DdzServer* ddz_server_new(const DdzServerConfig* cfg)
{
    DdzServer* s;
    int i;

    if (net_init() != 0) { set_err(net_last_error()); return NULL; }

    s = (DdzServer*)calloc(1, sizeof(DdzServer));
    if (!s) { net_shutdown(); set_err("out of memory"); return NULL; }

    if (cfg) s->cfg = *cfg;
    if (s->cfg.port <= 0) s->cfg.port = DDZ_DEFAULT_PORT;
    if (s->cfg.bot_seats < 0) s->cfg.bot_seats = 0;
    if (s->cfg.bot_seats > 7) s->cfg.bot_seats = 7;
    s->cfg.res_dir[DDZ_RES_PATH_MAX - 1] = '\0';
    if (s->cfg.res_dir_count < 0) s->cfg.res_dir_count = 0;
    if (s->cfg.res_dir_count > DDZ_RES_MAX_PACKS) s->cfg.res_dir_count = DDZ_RES_MAX_PACKS;
    for (i = 0; i < DDZ_RES_MAX_PACKS; ++i) {
        s->cfg.res_dirs[i][DDZ_RES_PATH_MAX - 1] = '\0';
    }

    s->res_policy = s->cfg.res_policy;
    if (s->res_policy < DDZ_RES_POLICY_NONE) s->res_policy = DDZ_RES_POLICY_NONE;
    if (s->res_policy > DDZ_RES_POLICY_REQUIRED) s->res_policy = DDZ_RES_POLICY_REQUIRED;
    s->cfg.res_policy = s->res_policy;

    ddz_msg_catalog_init_default(&s->msg_catalog);
    s->res_store = ddz_res_store_new();
    if (!s->res_store) {
        set_err("out of memory");
        free(s);
        net_shutdown();
        return NULL;
    }

    {
        const char* dir_ptrs[DDZ_RES_MAX_PACKS];
        int dir_n = 0;
        if (s->cfg.res_dir_count > 0) {
            for (i = 0; i < s->cfg.res_dir_count; ++i) {
                if (s->cfg.res_dirs[i][0] != '\0') {
                    dir_ptrs[dir_n++] = s->cfg.res_dirs[i];
                }
            }
        } else if (s->cfg.res_dir[0] != '\0') {
            dir_ptrs[dir_n++] = s->cfg.res_dir;
        }

        if (dir_n > 0) {
            char res_err[256];
            DdzMessageCatalog* cat_out =
                (s->res_policy != DDZ_RES_POLICY_NONE) ? &s->msg_catalog : NULL;
            res_err[0] = '\0';
            if (ddz_res_store_load_dirs(s->res_store, dir_ptrs, dir_n,
                                        (s->res_policy == DDZ_RES_POLICY_REQUIRED) ? 1 : 0,
                                        cat_out,
                                        res_err, (int)sizeof(res_err)) != 0) {
                if (s->res_policy == DDZ_RES_POLICY_REQUIRED) {
                    set_err(res_err[0] ? res_err : "failed to load required resource directory");
                    ddz_res_store_free(s->res_store);
                    free(s);
                    net_shutdown();
                    return NULL;
                }
                printf("[res] warning: failed to load resource dir(s): %s\n",
                       res_err[0] ? res_err : "unknown error");
                fflush(stdout);
                ddz_msg_catalog_init_default(&s->msg_catalog);
            }
        }
    }

    s->running = 0;
    s->fill_bots_req = 0;
    s->th = NULL;
    s->round_no = 0;
    s->awaiting_rematch = 0;

    s->out = (DdzOutbox*)calloc(1, sizeof(DdzOutbox));
    s->seed_used = s->cfg.seed ? s->cfg.seed : (unsigned)time(NULL);
    s->bot_rng = s->seed_used ^ (unsigned)GetTickCount() ^ 0x9E3779B9u;
    if (s->bot_rng == 0) s->bot_rng = 2463534242u;
    if (s->cfg.bid_timeout_ms < 0) {
        s->bid_timeout_ms = 0u;
    } else if (s->cfg.bid_timeout_ms == 0) {
        s->bid_timeout_ms = (DWORD)DDZ_BID_TIMEOUT_SEC * 1000u;
    } else {
        s->bid_timeout_ms = (DWORD)s->cfg.bid_timeout_ms;
    }
    if (s->cfg.play_timeout_ms < 0) {
        s->play_timeout_ms = 0u;
    } else if (s->cfg.play_timeout_ms == 0) {
        s->play_timeout_ms = (DWORD)DDZ_PLAY_TIMEOUT_SEC * 1000u;
    } else {
        s->play_timeout_ms = (DWORD)s->cfg.play_timeout_ms;
    }
    clear_bot_wait(s);
    clear_turn_timer(s);
    s->game = game_new(s->seed_used);
    if (!s->out || !s->game) {
        set_err("out of memory");
        ddz_res_store_free(s->res_store);
        free(s->out);
        game_free(s->game);
        free(s);
        net_shutdown();
        return NULL;
    }
    game_set_first_bidder(s->game, s->cfg.first_bidder);

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        s->is_bot[i] = (s->cfg.bot_seats >> i) & 1;
        s->ready[i] = s->is_bot[i] ? 1 : 0;
        s->joined[i] = 0;
        s->conn[i] = NULL;
        if (s->is_bot[i]) {
            snprintf(s->nick[i], DDZ_NICK_LEN, "Bot%d", i + 1);
            set_seat_default_avatar_res(s, i);
            set_seat_profile_res(s, i, "", s->nick[i]);
        } else {
            s->nick[i][0] = '\0';
        }
    }

    s->lst = net_listen(s->cfg.port);
    if (!s->lst) {
        set_err(net_last_error());
        ddz_res_store_free(s->res_store);
        game_free(s->game);
        free(s->out);
        free(s);
        net_shutdown();
        return NULL;
    }

    s->udp = net_udp_open(s->cfg.port, 0);

    return s;
}

int ddz_server_run(DdzServer* s)
{
    char ip[64];

    if (!s) return -1;

    net_local_ip(ip, sizeof(ip));
    printf("ddz_server listening on %s:%d\n", ip, s->cfg.port);
    printf("  bots mask = %d, seed = %u%s\n",
                s->cfg.bot_seats, s->seed_used, s->cfg.seed ? "" : " (time)");
    printf("  res policy = %s", ddz_res_policy_to_str(s->res_policy));
    {
        int has_dirs = (s->cfg.res_dir_count > 0 || s->cfg.res_dir[0] != '\0') ? 1 : 0;
        if (has_dirs) {
            int tcount = 0;
            uint64_t tbytes = 0u;
            const char* first_dir = (s->cfg.res_dir_count > 0) ? s->cfg.res_dirs[0] : s->cfg.res_dir;
            int pack_n = (s->cfg.res_dir_count > 0) ? s->cfg.res_dir_count : 1;
            ddz_res_store_theme_totals(s->res_store, &tcount, &tbytes);
            printf(" (packs=%d, top=%s, theme_items=%d, theme_bytes=%llu)",
                   pack_n, first_dir, tcount, (unsigned long long)tbytes);
        }
        printf("\n");
        if (has_dirs && s->res_policy == DDZ_RES_POLICY_NONE) {
            printf("  [res] warning: res_dir is set, but res_policy=NONE disables theme distribution\n");
        }
    }
    printf("  clients on this LAN connect to %s:%d\n", ip, s->cfg.port);
    printf("  waiting for players... (Ctrl+C to stop)\n");
    fflush(stdout);

    s->running = 1;

    /* bot 造出来的房间：不需要等任何人 */
    for (;;) {
        if (!s->running) break;
        step(s);
    }
    return 0;
}

static DWORD WINAPI server_thread_proc(LPVOID arg)
{
    ddz_server_run((DdzServer*)arg);
    return 0;
}

int ddz_server_start_async(DdzServer* s)
{
    if (!s || s->th) return -1;
    s->th = CreateThread(NULL, 0, server_thread_proc, s, 0, NULL);
    return s->th ? 0 : -1;
}

void ddz_server_stop(DdzServer* s)
{
    if (!s) return;
    s->running = 0;
}

int ddz_server_fill_bots(DdzServer* s)
{
    if (!s) return -1;
    s->fill_bots_req = 1;
    return 0;
}

void ddz_server_free(DdzServer* s)
{
    int i;

    if (!s) return;

    s->running = 0;
    if (s->th) {
        WaitForSingleObject(s->th, INFINITE);
        CloseHandle(s->th);
        s->th = NULL;
    }

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (s->conn[i]) { net_close(s->conn[i]); s->conn[i] = NULL; }
        res_tx_clear(&s->seat_tx[i]);
        res_rx_clear(&s->seat_rx[i]);
    }
    for (i = 0; i < DDZ_MAX_PENDING; ++i) {
        close_pending(s, i);
    }
    if (s->udp) { net_udp_close(s->udp); s->udp = NULL; }
    if (s->lst) { net_listener_free(s->lst); s->lst = NULL; }
    ddz_res_store_free(s->res_store);
    s->res_store = NULL;
    game_free(s->game);
    free(s->out);
    free(s);
    net_shutdown();
    set_err("");
}
