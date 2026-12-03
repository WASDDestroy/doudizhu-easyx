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
#include "game.h"
#include "ddz_server.h"
#include "ddz_bot.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#define DDZ_BOT_DELAY_MIN_MS 1000u
#define DDZ_BOT_DELAY_MAX_MS 5000u

struct DdzServer {
    DdzServerConfig cfg;
    NetListener*    lst;
    NetConn*        conn[DDZ_NUM_SEATS];
    char            nick[DDZ_NUM_SEATS][DDZ_NICK_LEN];
    int             joined[DDZ_NUM_SEATS];
    int             ready[DDZ_NUM_SEATS];
    int             is_bot[DDZ_NUM_SEATS];

    DdzGame*        game;
    DdzOutbox*      out;          /* 64KB，放堆上 */

    volatile int    running;
    volatile int    fill_bots_req;
    HANDLE          th;
    char            err[256];
    int             round_no;
    unsigned        seed_used;

    int             bot_wait_active;
    int             bot_wait_seat;
    int             bot_wait_phase;
    DWORD           bot_wait_start;
    DWORD           bot_wait_ms;
    unsigned        bot_rng;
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
    case DDZ_ERR_ROOM_FULL:      return "ROOM_FULL";
    case DDZ_ERR_BAD_SEAT:       return "BAD_SEAT";
    case DDZ_ERR_ALREADY_JOINED: return "ALREADY_JOINED";
    case DDZ_ERR_BAD_COMBO:      return "BAD_COMBO";
    case DDZ_ERR_CARD_NOT_OWNED: return "CARD_NOT_OWNED";
    case DDZ_ERR_CANNOT_BEAT:    return "CANNOT_BEAT";
    case DDZ_ERR_MUST_BEAT:      return "MUST_BEAT";
    case DDZ_ERR_BAD_BID:        return "BAD_BID";
    default:                     return "INTERNAL";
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

/* ------------------------------------------------------------ 牌局驱动 */

static void drive_bots(DdzServer* s);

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
    vlog(s, "[room] round %d start", s->round_no);
    game_start(s->game, s->out);
    flush(s);
    clear_bot_wait(s);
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
        reset_ready(s);
        game_abort(s->game);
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
}

/* ------------------------------------------------------------ 连接管理 */

static void on_disconnect(DdzServer* s, int seat);

static void accept_new(DdzServer* s)
{
    NetConn* c;
    int seat = -1, i;

    c = net_accept(s->lst);
    if (!c) return;

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (!s->conn[i] && !s->is_bot[i]) { seat = i; break; }
    }
    if (seat < 0) {
        net_send_line(c, "ERR 1010 ROOM_FULL");
        net_send_pending(c);
        net_close(c);
        return;
    }

    s->conn[seat] = c;
    s->joined[seat] = 0;
    s->ready[seat] = 0;
    s->nick[seat][0] = '\0';

    vlog(s, "[room] seat %d connected", seat);
}

static void on_disconnect(DdzServer* s, int seat)
{
    int was_joined = s->joined[seat];
    char name[DDZ_NICK_LEN];

    memcpy(name, s->nick[seat], sizeof(name));
    name[DDZ_NICK_LEN - 1] = '\0';

    if (s->conn[seat]) {
        net_close(s->conn[seat]);
        s->conn[seat] = NULL;
    }
    s->joined[seat] = 0;
    s->ready[seat] = 0;
    s->nick[seat][0] = '\0';

    vlog(s, "[room] seat %d disconnected", seat);

    if (was_joined) {
        broadcast(s, "SEAT_LEAVE %d", seat);
    }

    if (game_phase(s->game) != DDZ_PHASE_WAITING) {
        clear_bot_wait(s);
        game_abort(s->game);
        reset_ready(s);
        broadcast(s, "INFO aborted: player left");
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

        {
            char buf[DDZ_LINE_MAX];
            int k;
            snprintf(buf, sizeof(buf), "HELLO %d %d", DDZ_PROTOCOL_VERSION, seat);
            deliver(s, seat, buf);
            for (k = 0; k < DDZ_NUM_SEATS; ++k) {
                if (k != seat && (s->joined[k] || s->is_bot[k])) {
                    snprintf(buf, sizeof(buf), "SEAT %d %s", k, s->nick[k]);
                    deliver(s, seat, buf);
                }
            }
        }
        broadcast(s, "SEAT %d %s", seat, s->nick[seat]);
        check_start(s);
        return;
    }

    if (strcmp(cmd, "PING") == 0) {
        deliver(s, seat, "PONG");
        return;
    }

    if (!s->joined[seat]) {
        send_err(s, seat, DDZ_ERR_NOT_JOINED);
        return;
    }

    if (strcmp(cmd, "QUIT") == 0) {
        on_disconnect(s, seat);
        return;
    }

    if (strcmp(cmd, "READY") == 0) {
        if (game_phase(s->game) != DDZ_PHASE_WAITING) {
            send_err(s, seat, DDZ_ERR_BAD_PHASE);
            return;
        }
        s->ready[seat] = 1;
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
        drive_bots(s);
        return;
    }

    if (strcmp(cmd, "PASS") == 0) {
        int rc = game_pass(s->game, seat, s->out);
        if (rc != 0) { send_err(s, seat, rc); return; }
        flush(s);
        drive_bots(s);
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

    send_err(s, seat, DDZ_ERR_BAD_COMMAND);
}

static void pump_conn(DdzServer* s, int seat)
{
    char line[DDZ_LINE_MAX + 1];

    for (;;) {
        int r;

        if (!s->conn[seat]) return;

        r = net_recv_line(s->conn[seat], line, sizeof(line));
        if (r > 0) {
            vlog(s, "  recv %d: %s", seat, line);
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
    SOCKET lh;
    int i, rc;

    FD_ZERO(&rd);
    FD_ZERO(&wr);

    lh = (SOCKET)net_listener_handle(s->lst);
    if (lh != INVALID_SOCKET) FD_SET(lh, &rd);

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (!s->conn[i]) continue;
        {
            intptr_t h = net_handle(s->conn[i]);
            if (h == (intptr_t)INVALID_SOCKET) continue;
            FD_SET((SOCKET)h, &rd);
            if (net_has_pending(s->conn[i])) FD_SET((SOCKET)h, &wr);
        }
    }

    tv.tv_sec = 0;
    tv.tv_usec = 10000;   /* 10ms：足够跟手，也不会空转烧 CPU */
    rc = select(0, &rd, &wr, NULL, &tv);

    if (rc > 0) {
        if (lh != INVALID_SOCKET && FD_ISSET(lh, &rd)) {
            accept_new(s);
        }
        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            intptr_t h;
            if (!s->conn[i]) continue;
            h = net_handle(s->conn[i]);
            if (h == (intptr_t)INVALID_SOCKET) continue;
            if (FD_ISSET((SOCKET)h, &rd)) pump_conn(s, i);
        }
    }

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (s->conn[i] && net_has_pending(s->conn[i])) {
            net_send_pending(s->conn[i]);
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
                    broadcast(s, "SEAT %d %s", i, s->nick[i]);
                }
            }
        }
    }

    check_start(s);
    drive_bots(s);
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

    s->running = 0;
    s->fill_bots_req = 0;
    s->th = NULL;
    s->round_no = 0;

    s->out = (DdzOutbox*)calloc(1, sizeof(DdzOutbox));
    s->seed_used = s->cfg.seed ? s->cfg.seed : (unsigned)time(NULL);
    s->bot_rng = s->seed_used ^ (unsigned)GetTickCount() ^ 0x9E3779B9u;
    if (s->bot_rng == 0) s->bot_rng = 2463534242u;
    clear_bot_wait(s);
    s->game = game_new(s->seed_used);
    if (!s->out || !s->game) {
        set_err("out of memory");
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
        } else {
            s->nick[i][0] = '\0';
        }
    }

    s->lst = net_listen(s->cfg.port);
    if (!s->lst) {
        set_err(net_last_error());
        game_free(s->game);
        free(s->out);
        free(s);
        net_shutdown();
        return NULL;
    }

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
    }
    if (s->lst) { net_listener_free(s->lst); s->lst = NULL; }
    game_free(s->game);
    free(s->out);
    free(s);
    net_shutdown();
    set_err("");
}
