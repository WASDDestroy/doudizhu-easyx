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

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EV_QUEUE_MAX 256

struct DdzClient {
    NetConn*            conn;
    HANDLE              th;
    volatile LONG       alive;

    CRITICAL_SECTION    mu;
    DdzEvent            q[EV_QUEUE_MAX];
    int                 q_head;
    int                 q_count;
    char                err[256];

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

/* 加锁调用 */
static void push_event(DdzClient* c, const DdzEvent* e)
{
    EnterCriticalSection(&c->mu);
    enqueue_event_locked(c, e);
    LeaveCriticalSection(&c->mu);
}

/* --------------------------------------------------------------- 解析 */

static void on_line(DdzClient* c, char* line)
{
    DdzEvent e;
    char* p = line;
    char* cmd;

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
        e.type = DDZ_EV_CONNECTED;
        e.seat = c->my_seat;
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
        if (seat >= 0 && seat < DDZ_NUM_SEATS) c->nick[seat][0] = '\0';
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
        e.type = DDZ_EV_ERROR;
        e.value = code;
        if (txt) snprintf(e.text, sizeof(e.text), "%s", txt);
    } else if (strcmp(cmd, "INFO") == 0) {
        e.type = DDZ_EV_INFO;
        {
            char* rest = p;
            snprintf(e.text, sizeof(e.text), "%s", rest ? rest : "");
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
}

/* --------------------------------------------------------------- 收包线程 */

static void recv_loop(DdzClient* c)
{
    char line[DDZ_LINE_MAX + 1];

    while (InterlockedCompareExchange(&c->alive, 0, 0) != 0) {
        int r;

        if (!c->conn) break;

        r = net_recv_line(c->conn, line, sizeof(line));
        if (r > 0) {
            on_line(c, line);
            continue;
        }
        if (r == 0) {
            /* 没有完整行：睡 5ms 再看，避免空转烧 CPU */
            Sleep(5);
            continue;
        }

        /* -1 对端关闭 / -2 出错 / -3 超长：都当成断线 */
        {
            DdzEvent e;
            memset(&e, 0, sizeof(e));
            e.type = DDZ_EV_DISCONNECTED;
            e.seat = -1;
            push_event(c, &e);
            EnterCriticalSection(&c->mu);
            c->connected = 0;
            LeaveCriticalSection(&c->mu);
            InterlockedExchange(&c->alive, 0);
            break;
        }
    }
}

static DWORD WINAPI recv_thread_proc(LPVOID arg)
{
    recv_loop((DdzClient*)arg);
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
    c->my_seat = -1;
    c->phase = DDZ_PHASE_WAITING;
    c->turn = -1;
    c->landlord = -1;
    c->mult = 1;
    return c;
}

int ddz_client_connect(DdzClient* c, const char* host, int port, const char* nick)
{
    char buf[DDZ_LINE_MAX];

    if (!c) return -1;
    if (c->conn) return -1;

    c->conn = net_connect(host, port);
    if (!c->conn) {
        snprintf(c->err, sizeof(c->err), "%s", net_last_error());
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
        snprintf(c->err, sizeof(c->err), "CreateThread failed");
        net_close(c->conn);
        c->conn = NULL;
        return -1;
    }
    return 0;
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
    if (!c) return;
    ddz_client_close(c);
    DeleteCriticalSection(&c->mu);
    free(c);
    net_shutdown();
}

/* --------------------------------------------------------------- 命令 */

static int send_cmd(DdzClient* c, const char* fmt, ...)
{
    char buf[DDZ_LINE_MAX];
    va_list ap;

    if (!c || !c->conn) return -1;

    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    if (net_send_line(c->conn, buf) != 0) {
        snprintf(c->err, sizeof(c->err), "send failed");
        return -1;
    }
    return 0;
}

int ddz_client_ready(DdzClient* c) { return send_cmd(c, "READY"); }
int ddz_client_bid(DdzClient* c, int score) { return send_cmd(c, "BID %d", score); }
int ddz_client_pass(DdzClient* c) { return send_cmd(c, "PASS"); }
int ddz_client_ping(DdzClient* c) { return send_cmd(c, "PING"); }
int ddz_client_sync(DdzClient* c) { return send_cmd(c, "SYNC"); }

int ddz_client_play(DdzClient* c, const int* cards, int n)
{
    char buf[DDZ_LINE_MAX];
    int i, m;

    if (!c || !c->conn) return -1;
    if (!cards || n <= 0 || n > DDZ_MAX_HAND) return -1;

    m = snprintf(buf, sizeof(buf), "PLAY");
    for (i = 0; i < n; ++i) {
        int w;
        if (m >= (int)sizeof(buf) - 6) break;
        w = snprintf(buf + m, sizeof(buf) - (size_t)m, " %d", cards[i]);
        if (w < 0) break;
        m += w;
    }
    if (net_send_line(c->conn, buf) != 0) return -1;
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
