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
#include "game.h"
#include "messages.h"
#include "ddz_server.h"
#include "ddz_bot.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#define DDZ_BOT_DELAY_MIN_MS   1000u
#define DDZ_BOT_DELAY_MAX_MS   5000u
#define DDZ_MAX_PENDING        8
#define DDZ_PENDING_TIMEOUT_MS 15000u

struct DdzServer {
    DdzServerConfig cfg;
    NetListener*    lst;
    NetUdp*         udp;
    NetConn*        conn[DDZ_NUM_SEATS];
    NetConn*        pending[DDZ_MAX_PENDING];
    DWORD           pending_since[DDZ_MAX_PENDING];
    char            nick[DDZ_NUM_SEATS][DDZ_NICK_LEN];
    int             joined[DDZ_NUM_SEATS];
    int             ready[DDZ_NUM_SEATS];
    int             is_bot[DDZ_NUM_SEATS];

    char*           avatar_b64[DDZ_NUM_SEATS];
    int             avatar_b64_len[DDZ_NUM_SEATS];
    char*           avatar_rx[DDZ_NUM_SEATS];
    int             avatar_rx_len[DDZ_NUM_SEATS];
    int             avatar_rx_expected[DDZ_NUM_SEATS];
    int             avatar_rx_active[DDZ_NUM_SEATS];

    DdzGame*        game;
    DdzOutbox*      out;          /* 64KB，放堆上 */

    volatile int    running;
    volatile int    fill_bots_req;
    HANDLE          th;
    char            err[256];
    int             round_no;
    int             awaiting_rematch;
    unsigned        seed_used;

    int             bot_wait_active;
    int             bot_wait_seat;
    int             bot_wait_phase;
    DWORD           bot_wait_start;
    DWORD           bot_wait_ms;
    unsigned        bot_rng;

    DWORD           bid_timeout_ms;   /* 0 = 禁用 */
    DWORD           play_timeout_ms;  /* 0 = 禁用 */
    int             turn_timer_active;
    unsigned        turn_timer_seq;
    DWORD           turn_timer_start;
    DWORD           turn_timer_ms;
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
    case DDZ_ERR_BAD_MSG_ID:     return "BAD_MSG_ID";
    case DDZ_ERR_FORBIDDEN_SCOPE: return "FORBIDDEN_SCOPE";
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

/* ----------------------------------------------------------- 头像缓冲 */

static void clear_avatar_rx(DdzServer* s, int seat)
{
    if (!s || seat < 0 || seat >= DDZ_NUM_SEATS) return;
    free(s->avatar_rx[seat]);
    s->avatar_rx[seat] = NULL;
    s->avatar_rx_len[seat] = 0;
    s->avatar_rx_expected[seat] = 0;
    s->avatar_rx_active[seat] = 0;
}

static void clear_avatar_stored(DdzServer* s, int seat)
{
    if (!s || seat < 0 || seat >= DDZ_NUM_SEATS) return;
    free(s->avatar_b64[seat]);
    s->avatar_b64[seat] = NULL;
    s->avatar_b64_len[seat] = 0;
}

static int set_seat_avatar_b64(DdzServer* s, int seat, const char* b64, int len)
{
    char* copy;
    if (!s || seat < 0 || seat >= DDZ_NUM_SEATS || !b64 || len <= 0) return -1;
    copy = (char*)malloc((size_t)len + 1u);
    if (!copy) return -1;
    memcpy(copy, b64, (size_t)len);
    copy[len] = '\0';
    free(s->avatar_b64[seat]);
    s->avatar_b64[seat] = copy;
    s->avatar_b64_len[seat] = len;
    return 0;
}

static void set_seat_avatar_default(DdzServer* s, int seat)
{
    char magic_b64[64];
    int len;
    if (!s || seat < 0 || seat >= DDZ_NUM_SEATS) return;
    len = ddz_avatar_encode_magic_b64(magic_b64, (int)sizeof(magic_b64));
    if (len > 0) {
        set_seat_avatar_b64(s, seat, magic_b64, len);
    }
}

static void deliver_seat_avatar(DdzServer* s, int dst_seat, int src_seat)
{
    char line[DDZ_LINE_MAX];
    const char* b64;
    int total_len;
    int off = 0;

    if (!s || dst_seat < 0 || dst_seat >= DDZ_NUM_SEATS ||
        src_seat < 0 || src_seat >= DDZ_NUM_SEATS) {
        return;
    }
    if (!s->conn[dst_seat]) return;
    if (!s->avatar_b64[src_seat] || s->avatar_b64_len[src_seat] <= 0) {
        set_seat_avatar_default(s, src_seat);
    }
    b64 = s->avatar_b64[src_seat];
    total_len = s->avatar_b64_len[src_seat];
    if (!b64 || total_len <= 0) return;

    snprintf(line, sizeof(line), "AVATAR_BEGIN %d %d", src_seat, total_len);
    deliver(s, dst_seat, line);

    while (off < total_len) {
        int chunk_len = total_len - off;
        if (chunk_len > DDZ_AVATAR_CHUNK_B64_LEN) {
            chunk_len = DDZ_AVATAR_CHUNK_B64_LEN;
        }
        snprintf(line, sizeof(line), "AVATAR_DATA %d %.*s", src_seat, chunk_len, b64 + off);
        deliver(s, dst_seat, line);
        off += chunk_len;
    }

    snprintf(line, sizeof(line), "AVATAR_END %d", src_seat);
    deliver(s, dst_seat, line);
}

static void broadcast_seat_avatar(DdzServer* s, int src_seat)
{
    int k;
    for (k = 0; k < DDZ_NUM_SEATS; ++k) {
        deliver_seat_avatar(s, k, src_seat);
    }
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

    snprintf(buf, (size_t)cap, "ROOM %d %d %d %d %d %d %s",
             DDZ_PROTOCOL_VERSION, s->cfg.port, game_phase(s->game),
             occupied, DDZ_NUM_SEATS, bots, host_nick);
}

static void close_pending(DdzServer* s, int slot)
{
    if (!s || slot < 0 || slot >= DDZ_MAX_PENDING) return;
    if (s->pending[slot]) {
        net_close(s->pending[slot]);
        s->pending[slot] = NULL;
    }
    s->pending_since[slot] = 0;
}

static void send_pending_err(NetConn* c, int code)
{
    char buf[DDZ_LINE_MAX];
    if (!c) return;
    snprintf(buf, sizeof(buf), "ERR %d %s", code, err_text(code));
    net_send_line(c, buf);
}

static void accept_new(DdzServer* s)
{
    NetConn* c;
    int slot = -1, i;

    c = net_accept(s->lst);
    if (!c) return;

    for (i = 0; i < DDZ_MAX_PENDING; ++i) {
        if (!s->pending[i]) { slot = i; break; }
    }
    if (slot < 0) {
        net_send_line(c, "ERR 1010 ROOM_FULL");
        net_send_pending(c);
        net_close(c);
        return;
    }

    s->pending[slot] = c;
    s->pending_since[slot] = GetTickCount();
    vlog(s, "[room] pending slot %d connected", slot);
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
    clear_avatar_rx(s, seat);
    clear_avatar_stored(s, seat);

    vlog(s, "[room] seat %d disconnected", seat);

    if (was_joined) {
        broadcast(s, "SEAT_LEAVE %d", seat);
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
        clear_avatar_rx(s, seat);
        set_seat_avatar_default(s, seat);

        {
            char buf[DDZ_LINE_MAX];
            int k;
            snprintf(buf, sizeof(buf), "HELLO %d %d", DDZ_PROTOCOL_VERSION, seat);
            deliver(s, seat, buf);
            for (k = 0; k < DDZ_NUM_SEATS; ++k) {
                if (k != seat && (s->joined[k] || s->is_bot[k])) {
                    snprintf(buf, sizeof(buf), "SEAT %d %s", k, s->nick[k]);
                    deliver(s, seat, buf);
                    deliver_seat_avatar(s, seat, k);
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

    if (strcmp(cmd, "PROBE") == 0) {
        char buf[DDZ_LINE_MAX];
        format_room_line(s, buf, sizeof(buf));
        deliver(s, seat, buf);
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

    if (strcmp(cmd, "AVATAR_BEGIN") == 0) {
        char* tok = next_tok(&p);
        int total_len = 0;
        if (!parse_int(tok, &total_len) || next_tok(&p) != NULL ||
            total_len < 1 || total_len > DDZ_AVATAR_MAX_B64_LEN || (total_len % 4) != 0) {
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }
        clear_avatar_rx(s, seat);
        s->avatar_rx[seat] = (char*)malloc((size_t)total_len + 1u);
        if (!s->avatar_rx[seat]) {
            send_err(s, seat, DDZ_ERR_INTERNAL);
            return;
        }
        s->avatar_rx[seat][0] = '\0';
        s->avatar_rx_expected[seat] = total_len;
        s->avatar_rx_len[seat] = 0;
        s->avatar_rx_active[seat] = 1;
        return;
    }

    if (strcmp(cmd, "AVATAR_DATA") == 0) {
        char* chunk = next_tok(&p);
        int clen;
        if (!s->avatar_rx_active[seat] || !chunk || !*chunk || next_tok(&p) != NULL) {
            clear_avatar_rx(s, seat);
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }
        clen = (int)strlen(chunk);
        if (!ddz_b64_is_valid_chunk(chunk, clen) ||
            s->avatar_rx_len[seat] + clen > s->avatar_rx_expected[seat]) {
            clear_avatar_rx(s, seat);
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }
        memcpy(s->avatar_rx[seat] + s->avatar_rx_len[seat], chunk, (size_t)clen);
        s->avatar_rx_len[seat] += clen;
        s->avatar_rx[seat][s->avatar_rx_len[seat]] = '\0';
        return;
    }

    if (strcmp(cmd, "AVATAR_END") == 0) {
        int is_magic = 0;
        if (next_tok(&p) != NULL ||
            !s->avatar_rx_active[seat] ||
            s->avatar_rx_len[seat] != s->avatar_rx_expected[seat] ||
            !s->avatar_rx[seat]) {
            clear_avatar_rx(s, seat);
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }
        if (!ddz_avatar_validate_b64(s->avatar_rx[seat], s->avatar_rx_len[seat], &is_magic)) {
            clear_avatar_rx(s, seat);
            send_err(s, seat, DDZ_ERR_BAD_COMMAND);
            return;
        }
        if (set_seat_avatar_b64(s, seat, s->avatar_rx[seat], s->avatar_rx_len[seat]) != 0) {
            clear_avatar_rx(s, seat);
            send_err(s, seat, DDZ_ERR_INTERNAL);
            return;
        }
        clear_avatar_rx(s, seat);
        vlog(s, "[room] seat %d avatar updated (%s)", seat, is_magic ? "default" : "bitmap");
        broadcast_seat_avatar(s, seat);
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
        if (!ddz_messages_is_valid_id(msg_id)) {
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
    NetConn* c = s->pending[slot];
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
        s->pending_since[slot] = GetTickCount();
        return;
    }

    if (strcmp(cmd, "PING") == 0) {
        net_send_line(c, "PONG");
        s->pending_since[slot] = GetTickCount();
        return;
    }

    if (strcmp(cmd, "QUIT") == 0) {
        close_pending(s, slot);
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

        for (i = 0; i < DDZ_NUM_SEATS; ++i) {
            if (!s->conn[i] && !s->is_bot[i]) { seat = i; break; }
        }
        if (seat < 0) {
            send_pending_err(c, DDZ_ERR_ROOM_FULL);
            net_send_pending(c);
            close_pending(s, slot);
            return;
        }

        s->pending[slot] = NULL;
        s->pending_since[slot] = 0;
        s->conn[seat] = c;
        s->joined[seat] = 1;
        s->ready[seat] = 0;
        strncpy(s->nick[seat], nick, DDZ_NICK_LEN - 1);
        s->nick[seat][DDZ_NICK_LEN - 1] = '\0';
        clear_avatar_rx(s, seat);
        set_seat_avatar_default(s, seat);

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
                    deliver_seat_avatar(s, seat, k);
                }
            }
        }
        broadcast(s, "SEAT %d %s", seat, s->nick[seat]);
        check_start(s);
        return;
    }

    send_pending_err(c, DDZ_ERR_NOT_JOINED);
}

static void pump_pending(DdzServer* s, int slot)
{
    char line[DDZ_LINE_MAX + 1];

    for (;;) {
        int r;

        if (!s->pending[slot]) return;

        r = net_recv_line(s->pending[slot], line, sizeof(line));
        if (r > 0) {
            vlog(s, "  recv p%d: %s", slot, line);
            handle_pending_line(s, slot, line);
            if (!s->pending[slot]) return;
            continue;
        }
        if (r == 0) return;
        if (r == -3) {
            send_pending_err(s->pending[slot], DDZ_ERR_LINE_TOO_LONG);
            net_send_pending(s->pending[slot]);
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
    char line[DDZ_LINE_MAX + 1];

    for (;;) {
        int r;

        if (!s->conn[seat]) return;

        r = net_recv_line(s->conn[seat], line, sizeof(line));
        if (r > 0) {
            if (strncmp(line, "AVATAR_DATA ", 12) == 0) {
                vlog(s, "  recv %d: AVATAR_DATA (%d bytes)", seat, r);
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

    FD_ZERO(&rd);
    FD_ZERO(&wr);

    lh = (SOCKET)net_listener_handle(s->lst);
    if (lh != INVALID_SOCKET) FD_SET(lh, &rd);

    uh = (SOCKET)net_udp_handle(s->udp);
    if (uh != INVALID_SOCKET) FD_SET(uh, &rd);

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (!s->conn[i]) continue;
        if (net_has_input(s->conn[i])) has_buffered_in = 1;
        {
            intptr_t h = net_handle(s->conn[i]);
            if (h == (intptr_t)INVALID_SOCKET) continue;
            FD_SET((SOCKET)h, &rd);
            if (net_has_pending(s->conn[i])) FD_SET((SOCKET)h, &wr);
        }
    }

    for (j = 0; j < DDZ_MAX_PENDING; ++j) {
        if (!s->pending[j]) continue;
        if (net_has_input(s->pending[j])) has_buffered_in = 1;
        {
            intptr_t h = net_handle(s->pending[j]);
            if (h == (intptr_t)INVALID_SOCKET) continue;
            FD_SET((SOCKET)h, &rd);
            if (net_has_pending(s->pending[j])) FD_SET((SOCKET)h, &wr);
        }
    }

    tv.tv_sec = 0;
    tv.tv_usec = has_buffered_in ? 0 : 10000;   /* 10ms：足够跟手，也不会空转烧 CPU */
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
            if (!s->pending[j]) continue;
            h = net_handle(s->pending[j]);
            if (h == (intptr_t)INVALID_SOCKET) continue;
            if ((rc > 0 && FD_ISSET((SOCKET)h, &rd)) || net_has_input(s->pending[j])) {
                pump_pending(s, j);
            }
        }
    }

    now = GetTickCount();
    for (j = 0; j < DDZ_MAX_PENDING; ++j) {
        if (!s->pending[j]) continue;
        if (net_has_pending(s->pending[j])) {
            net_send_pending(s->pending[j]);
        }
        if ((DWORD)(now - s->pending_since[j]) >= DDZ_PENDING_TIMEOUT_MS) {
            close_pending(s, j);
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
                    set_seat_avatar_default(s, i);
                    broadcast(s, "SEAT %d %s", i, s->nick[i]);
                    broadcast_seat_avatar(s, i);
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
            set_seat_avatar_default(s, i);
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
        clear_avatar_rx(s, i);
        clear_avatar_stored(s, i);
    }
    for (i = 0; i < DDZ_MAX_PENDING; ++i) {
        close_pending(s, i);
    }
    if (s->udp) { net_udp_close(s->udp); s->udp = NULL; }
    if (s->lst) { net_listener_free(s->lst); s->lst = NULL; }
    game_free(s->game);
    free(s->out);
    free(s);
    net_shutdown();
    set_err("");
}
