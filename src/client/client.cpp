/* ============================================================================
 *  client.cpp —— 客户端库：内部一个收包线程 + 事件队列 + 本地镜像
 *
 *  对外的承诺（docs/02-接口约定.md）：
 *    - 所有回调都发生在主线程（其实根本没有回调，只有 poll）
 *    - 手牌只能通过 EV_HAND 整份覆盖，客户端不需要自己删牌
 *    - 头文件没有任何 STL 类型
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_client.h"

#include "tcp.h"
#include "avatar_codec.h"
#include "messages.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EV_QUEUE_MAX 256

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

    CRITICAL_SECTION    mu;
    CRITICAL_SECTION    send_mu;
    DdzEvent            q[EV_QUEUE_MAX];
    int                 q_head;
    int                 q_count;
    char                err[256];

    /* 本地待上传头像（跨重连保留，仅 ddz_client_free 释放） */
    char*               local_avatar_b64;
    int                 local_avatar_b64_len;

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

    /* 座位头像镜像及分片接收缓冲 */
    char*          seat_avatar_b64[DDZ_NUM_SEATS];
    int            seat_avatar_b64_len[DDZ_NUM_SEATS];
    unsigned char* seat_avatar_bmp[DDZ_NUM_SEATS];
    int            seat_avatar_bmp_len[DDZ_NUM_SEATS];
    int            seat_avatar_is_custom[DDZ_NUM_SEATS];
    char*          rx_avatar_buf[DDZ_NUM_SEATS];
    int            rx_avatar_len[DDZ_NUM_SEATS];
    int            rx_avatar_expected[DDZ_NUM_SEATS];
    int            rx_avatar_active[DDZ_NUM_SEATS];
};

/* --------------------------------------------------------------- 工具 */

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

/* 必须在持有 c->mu 锁时调用 */
static void clear_rx_avatar_locked(DdzClient* c, int seat)
{
    if (!c || seat < 0 || seat >= DDZ_NUM_SEATS) return;
    free(c->rx_avatar_buf[seat]);
    c->rx_avatar_buf[seat] = NULL;
    c->rx_avatar_len[seat] = 0;
    c->rx_avatar_expected[seat] = 0;
    c->rx_avatar_active[seat] = 0;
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
static int set_local_avatar_default_locked(DdzClient* c)
{
    char magic_b64[64];
    int len;
    char* copy;
    if (!c) return -1;
    len = ddz_avatar_encode_magic_b64(magic_b64, (int)sizeof(magic_b64));
    if (len <= 0) return -1;
    copy = (char*)malloc((size_t)len + 1u);
    if (!copy) return -1;
    memcpy(copy, magic_b64, (size_t)len + 1u);
    free(c->local_avatar_b64);
    c->local_avatar_b64 = copy;
    c->local_avatar_b64_len = len;
    return 0;
}

static int send_avatar_b64_over_conn(DdzClient* c, const char* b64, int len)
{
    char line[DDZ_LINE_MAX];
    NetConn* conn;
    int off = 0;
    int rc = 0;

    if (!c || !b64 || len <= 0) return -1;
    EnterCriticalSection(&c->mu);
    conn = c->conn;
    LeaveCriticalSection(&c->mu);
    if (!conn) return -1;

    EnterCriticalSection(&c->send_mu);
    snprintf(line, sizeof(line), "AVATAR_BEGIN %d", len);
    if (net_send_line(conn, line) != 0) {
        rc = -1;
    } else {
        while (off < len) {
            int chunk_len = len - off;
            if (chunk_len > DDZ_AVATAR_CHUNK_B64_LEN) {
                chunk_len = DDZ_AVATAR_CHUNK_B64_LEN;
            }
            snprintf(line, sizeof(line), "AVATAR_DATA %.*s", chunk_len, b64 + off);
            if (net_send_line(conn, line) != 0) {
                rc = -1;
                break;
            }
            off += chunk_len;
        }
        if (rc == 0 && net_send_line(conn, "AVATAR_END") != 0) {
            rc = -1;
        }
    }
    LeaveCriticalSection(&c->send_mu);
    return rc;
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

/* --------------------------------------------------------------- 解析 */

static void on_line(DdzClient* c, char* line)
{
    DdzEvent e;
    char* p = line;
    char* cmd;
    int need_send_avatar = 0;

    memset(&e, 0, sizeof(e));
    e.seat = -1;
    e.type = DDZ_EV_NONE;

    cmd = next_tok(&p);
    if (!cmd) return;

    EnterCriticalSection(&c->mu);

    if (strcmp(cmd, "HELLO") == 0) {
        next_tok(&p);                                    /* version */
        c->my_seat = toi(next_tok(&p), -1);
        c->connected = 1;
        InterlockedExchange(&c->connecting, 0);
        e.type = DDZ_EV_CONNECTED;
        e.seat = c->my_seat;
        need_send_avatar = 1;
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
            c->nick[seat][0] = '\0';
            clear_seat_avatar_locked(c, seat);
            clear_rx_avatar_locked(c, seat);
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
        next_tok(&p);                              /* main，客户端可用可不用 */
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
        if (!c->connected) {
            InterlockedExchange(&c->connecting, 0);
        }
        e.type = DDZ_EV_ERROR;
        e.value = code;
        if (txt) snprintf(e.text, sizeof(e.text), "%s", txt);
    } else if (strcmp(cmd, "INFO") == 0) {
        e.type = DDZ_EV_INFO;
        {
            char* rest = p;
            snprintf(e.text, sizeof(e.text), "%s", rest ? rest : "");
        }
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
    } else if (strcmp(cmd, "AVATAR_BEGIN") == 0) {
        int seat = toi(next_tok(&p), -1);
        int total_len = toi(next_tok(&p), -1);
        if (seat >= 0 && seat < DDZ_NUM_SEATS &&
            total_len >= 1 && total_len <= DDZ_AVATAR_MAX_B64_LEN && (total_len % 4) == 0) {
            clear_rx_avatar_locked(c, seat);
            c->rx_avatar_buf[seat] = (char*)malloc((size_t)total_len + 1u);
            if (c->rx_avatar_buf[seat]) {
                c->rx_avatar_buf[seat][0] = '\0';
                c->rx_avatar_expected[seat] = total_len;
                c->rx_avatar_len[seat] = 0;
                c->rx_avatar_active[seat] = 1;
            }
        }
        LeaveCriticalSection(&c->mu);
        return;
    } else if (strcmp(cmd, "AVATAR_DATA") == 0) {
        int seat = toi(next_tok(&p), -1);
        char* chunk = next_tok(&p);
        if (seat >= 0 && seat < DDZ_NUM_SEATS &&
            c->rx_avatar_active[seat] && chunk && *chunk) {
            int clen = (int)strlen(chunk);
            if (ddz_b64_is_valid_chunk(chunk, clen) &&
                c->rx_avatar_len[seat] + clen <= c->rx_avatar_expected[seat]) {
                memcpy(c->rx_avatar_buf[seat] + c->rx_avatar_len[seat], chunk, (size_t)clen);
                c->rx_avatar_len[seat] += clen;
                c->rx_avatar_buf[seat][c->rx_avatar_len[seat]] = '\0';
            } else {
                clear_rx_avatar_locked(c, seat);
            }
        }
        LeaveCriticalSection(&c->mu);
        return;
    } else if (strcmp(cmd, "AVATAR_END") == 0) {
        int seat = toi(next_tok(&p), -1);
        if (seat >= 0 && seat < DDZ_NUM_SEATS &&
            c->rx_avatar_active[seat] &&
            c->rx_avatar_buf[seat] &&
            c->rx_avatar_len[seat] == c->rx_avatar_expected[seat]) {
            char* b64 = c->rx_avatar_buf[seat];
            int b64_len = c->rx_avatar_len[seat];
            unsigned char* raw = (unsigned char*)malloc(DDZ_AVATAR_MAX_RAW_BYTES);
            int raw_len = -1;
            int accepted = 0;
            int is_custom = 0;

            if (raw) {
                raw_len = ddz_b64_decode(b64, b64_len, raw, DDZ_AVATAR_MAX_RAW_BYTES);
                if (raw_len > 0) {
                    if (ddz_avatar_is_magic_raw(raw, raw_len)) {
                        accepted = 1;
                        is_custom = 0;
                    } else if (ddz_avatar_validate_bmp(raw, raw_len, NULL, NULL, NULL)) {
                        accepted = 1;
                        is_custom = 1;
                    }
                }
            }

            if (accepted) {
                clear_seat_avatar_locked(c, seat);
                c->seat_avatar_b64[seat] = b64;
                c->seat_avatar_b64_len[seat] = b64_len;
                c->rx_avatar_buf[seat] = NULL;
                c->rx_avatar_len[seat] = 0;
                c->rx_avatar_expected[seat] = 0;
                c->rx_avatar_active[seat] = 0;

                if (is_custom) {
                    unsigned char* bmp_exact = (unsigned char*)realloc(raw, (size_t)raw_len);
                    c->seat_avatar_bmp[seat] = bmp_exact ? bmp_exact : raw;
                    c->seat_avatar_bmp_len[seat] = raw_len;
                    c->seat_avatar_is_custom[seat] = 1;
                    raw = NULL;
                } else {
                    c->seat_avatar_is_custom[seat] = 0;
                }
                e.type = DDZ_EV_AVATAR;
                e.seat = seat;
                e.value = is_custom;
            } else {
                clear_rx_avatar_locked(c, seat);
            }
            free(raw);
        } else if (seat >= 0 && seat < DDZ_NUM_SEATS) {
            clear_rx_avatar_locked(c, seat);
        }
        if (e.type == DDZ_EV_NONE) {
            LeaveCriticalSection(&c->mu);
            return;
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
        txt = ddz_messages_text(msg_id);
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

    if (need_send_avatar) {
        char* copy_b64 = NULL;
        int copy_len = 0;
        EnterCriticalSection(&c->mu);
        if (c->local_avatar_b64 && c->local_avatar_b64_len > 0) {
            copy_len = c->local_avatar_b64_len;
            copy_b64 = (char*)malloc((size_t)copy_len + 1u);
            if (copy_b64) {
                memcpy(copy_b64, c->local_avatar_b64, (size_t)copy_len + 1u);
            }
        }
        LeaveCriticalSection(&c->mu);
        if (copy_b64) {
            send_avatar_b64_over_conn(c, copy_b64, copy_len);
            free(copy_b64);
        }
    }
}

/* --------------------------------------------------------------- 收包线程 */

static void recv_loop(DdzClient* c)
{
    char line[DDZ_LINE_MAX + 1];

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

        r = net_recv_line(c->conn, line, sizeof(line));
        if (r > 0) {
            on_line(c, line);
            continue;
        }
        if (r == 0) {
            if (c->async_connect &&
                InterlockedCompareExchange(&c->connecting, 0, 0) != 0) {
                int timeout_ms = (c->connect_timeout_ms > 0)
                               ? c->connect_timeout_ms
                               : DDZ_CONNECT_TIMEOUT_MS;
                if ((int)(GetTickCount() - c->connect_start_tick) >= timeout_ms) {
                    fail_and_disconnect(c, "connect timeout");
                    break;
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
    char join_buf[DDZ_LINE_MAX];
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

    snprintf(join_buf, sizeof(join_buf), "JOIN %s",
             c->connect_nick[0] ? c->connect_nick : "player");
    if (net_send_line(conn, join_buf) != 0) {
        net_close(conn);
        fail_and_disconnect(c, "send JOIN failed");
        return 0;
    }

    while (InterlockedCompareExchange(&c->alive, 0, 0) != 0) {
        int pend = net_send_pending(conn);
        if (pend < 0) {
            net_close(conn);
            fail_and_disconnect(c, "send JOIN failed");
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
    set_local_avatar_default_locked(c);
    return c;
}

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
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        clear_seat_avatar_locked(c, i);
        clear_rx_avatar_locked(c, i);
    }
}

int ddz_client_connect(DdzClient* c, const char* host, int port, const char* nick)
{
    char buf[DDZ_LINE_MAX];

    if (!c) return -1;
    if (c->conn || InterlockedCompareExchange(&c->alive, 0, 0) != 0) return -1;

    if (c->th) {
        WaitForSingleObject(c->th, INFINITE);
        CloseHandle(c->th);
        c->th = NULL;
    }

    EnterCriticalSection(&c->mu);
    reset_mirror_locked(c);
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

    snprintf(buf, sizeof(buf), "JOIN %s", nick ? nick : "player");
    if (net_send_line(c->conn, buf) != 0) {
        net_close(c->conn);
        c->conn = NULL;
        return -1;
    }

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
    LeaveCriticalSection(&c->mu);
}

void ddz_client_free(DdzClient* c)
{
    int i;
    if (!c) return;
    ddz_client_close(c);
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        clear_seat_avatar_locked(c, i);
        clear_rx_avatar_locked(c, i);
    }
    free(c->local_avatar_b64);
    c->local_avatar_b64 = NULL;
    c->local_avatar_b64_len = 0;
    DeleteCriticalSection(&c->send_mu);
    DeleteCriticalSection(&c->mu);
    free(c);
    net_shutdown();
}

/* --------------------------------------------------------------- 命令 */

static int send_cmd(DdzClient* c, const char* fmt, ...)
{
    char buf[DDZ_LINE_MAX];
    va_list ap;
    NetConn* conn;
    int send_rc;

    if (!c) return -1;
    EnterCriticalSection(&c->mu);
    conn = c->conn;
    LeaveCriticalSection(&c->mu);
    if (!conn) return -1;

    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    EnterCriticalSection(&c->send_mu);
    send_rc = net_send_line(conn, buf);
    LeaveCriticalSection(&c->send_mu);

    if (send_rc != 0) {
        EnterCriticalSection(&c->mu);
        snprintf(c->err, sizeof(c->err), "send failed");
        LeaveCriticalSection(&c->mu);
        return -1;
    }
    return 0;
}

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

/* 镜像字段由收包线程写、主线程读，所以每次读都加锁。
   单看某个 int 可能"看起来"不需要锁，但数组（手牌、张数）真的会被读坏。 */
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

int ddz_client_set_avatar_b64(DdzClient* c, const char* b64)
{
    char magic_b64[64];
    const char* src = b64;
    int len;
    int is_magic = 0;
    char* copy;
    int is_conn = 0;

    if (!c) return -1;
    if (!src || !*src) {
        len = ddz_avatar_encode_magic_b64(magic_b64, (int)sizeof(magic_b64));
        if (len <= 0) return -1;
        src = magic_b64;
    } else {
        size_t slen = strlen(src);
        if (slen == 0 || slen > (size_t)DDZ_AVATAR_MAX_B64_LEN) return -1;
        len = (int)slen;
        if (!ddz_avatar_validate_b64(src, len, &is_magic)) return -1;
    }

    copy = (char*)malloc((size_t)len + 1u);
    if (!copy) return -1;
    memcpy(copy, src, (size_t)len);
    copy[len] = '\0';

    EnterCriticalSection(&c->mu);
    free(c->local_avatar_b64);
    c->local_avatar_b64 = copy;
    c->local_avatar_b64_len = len;
    is_conn = c->connected;
    LeaveCriticalSection(&c->mu);

    if (is_conn) {
        return send_avatar_b64_over_conn(c, src, len);
    }
    return 0;
}

int ddz_client_set_avatar_bmp(DdzClient* c, const unsigned char* bmp, int bmp_len)
{
    int b64_len;
    char* b64;
    int rc;

    if (!c) return -1;
    if (!bmp || bmp_len <= 0) {
        return ddz_client_set_avatar_b64(c, NULL);
    }
    if (!ddz_avatar_validate_bmp(bmp, bmp_len, NULL, NULL, NULL)) {
        return -1;
    }
    b64_len = ddz_b64_encoded_len(bmp_len);
    if (b64_len <= 0 || b64_len > DDZ_AVATAR_MAX_B64_LEN) return -1;

    b64 = (char*)malloc((size_t)b64_len + 1u);
    if (!b64) return -1;
    if (ddz_b64_encode(bmp, bmp_len, b64, b64_len + 1) < 0) {
        free(b64);
        return -1;
    }
    rc = ddz_client_set_avatar_b64(c, b64);
    free(b64);
    return rc;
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
