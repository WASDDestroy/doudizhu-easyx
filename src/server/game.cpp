/* ============================================================================
 *  game.cpp —— 牌局状态机
 *
 *  规范：docs/01-协议规范.md（消息）、docs/03-规则说明.md（规则）
 * ========================================================================== */
#include "game.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct DdzGame {
    unsigned rng;

    int phase;
    int hand[DDZ_NUM_SEATS][DDZ_MAX_HAND];
    int n[DDZ_NUM_SEATS];
    int bottom[3];

    int landlord;      /* -1 未定 */
    int base;          /* 底分 = 地主叫分 */
    int mult;          /* 倍数 */
    int cur;           /* 该谁动 */
    int first_bidder;
    int bids_made;
    int top_bid;
    int top_seat;

    int      last_seat;   /* -1 = 当前无人出牌（首出） */
    DdzCombo last;
    int      pass_count;

    int win_side;
    int win_seat;
    unsigned turn_seq;
};

/* ------------------------------------------------------------- outbox */

void outbox_reset(DdzOutbox* o)
{
    if (o) o->n = 0;
}

void outbox_add(DdzOutbox* o, int target, const char* fmt, ...)
{
    va_list ap;

    if (!o || o->n >= DDZ_OUTBOX_MAX) return;

    va_start(ap, fmt);
    vsnprintf(o->line[o->n], DDZ_LINE_MAX, fmt, ap);
    va_end(ap);

    o->target[o->n] = target;
    ++o->n;
}

/* ---------------------------------------------------------------- rng */

static unsigned rng_next(unsigned* s)
{
    unsigned x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* -------------------------------------------------------------- 助手 */

static void count_line(const DdzGame* g, char* buf, int cap)
{
    snprintf(buf, (size_t)cap, "COUNT %d %d %d",
                  g->n[0], g->n[1], g->n[2]);
}

void game_hand_line(const DdzGame* g, int seat, char* buf, int cap)
{
    int i, m;

    if (!buf || cap <= 0) return;
    m = snprintf(buf, (size_t)cap, "HAND");
    for (i = 0; i < g->n[seat]; ++i) {
        int w;
        if (m >= cap - 1) break;
        w = snprintf(buf + m, (size_t)(cap - m), " %d", g->hand[seat][i]);
        if (w < 0) break;
        m += w;
    }
}

void game_state_line(const DdzGame* g, char* buf, int cap)
{
    int ls = g->last_seat;
    int lt = g->last.type, lm = g->last.main, ll = g->last.len;

    if (ls < 0) { ls = -1; lt = 0; lm = 0; ll = 0; }

    snprintf(buf, (size_t)cap,
                  "STATE %d %d %d %d %d %d %d %d %d %d %d %d %d",
                  g->phase, g->cur, g->landlord, g->base, g->mult,
                  g->top_bid, g->n[0], g->n[1], g->n[2], ls, lt, lm, ll);
}

/* ------------------------------------------------------------- 生命周期 */

DdzGame* game_new(unsigned seed)
{
    DdzGame* g = (DdzGame*)calloc(1, sizeof(DdzGame));
    if (!g) return NULL;
    g->rng = seed ? seed : 2463534242u;
    g->phase = DDZ_PHASE_WAITING;
    g->landlord = -1;
    g->base = 0;
    g->mult = 1;
    g->cur = -1;
    g->first_bidder = -1;
    g->last_seat = -1;
    g->win_side = -1;
    g->win_seat = -1;
    return g;
}

void game_free(DdzGame* g)
{
    free(g);
}

void game_set_first_bidder(DdzGame* g, int seat)
{
    if (g) g->first_bidder = seat;
}

static void become_landlord(DdzGame* g, int seat, DdzOutbox* out)
{
    int i;
    char buf[DDZ_LINE_MAX];

    g->landlord = seat;
    g->base = g->top_bid;

    for (i = 0; i < 3; ++i) {
        g->hand[seat][g->n[seat]++] = g->bottom[i];
    }
    ddz_sort_cards(g->hand[seat], g->n[seat]);

    outbox_add(out, -1, "LANDLORD %d %d %d %d %d",
               seat, g->bottom[0], g->bottom[1], g->bottom[2], g->base);

    game_hand_line(g, seat, buf, sizeof(buf));
    outbox_add(out, seat, "%s", buf);

    count_line(g, buf, sizeof(buf));
    outbox_add(out, -1, "%s", buf);

    g->phase = DDZ_PHASE_PLAYING;
    g->cur = seat;
    g->last_seat = -1;
    g->pass_count = 0;
    g->last.type = DDZ_COMBO_NONE;
    g->last.main = 0;
    g->last.len = 0;
    ++g->turn_seq;

    outbox_add(out, -1, "TURN %d 1 -1 0 0 0", seat);
}

void game_start(DdzGame* g, DdzOutbox* out)
{
    int deck[DDZ_NUM_CARDS];
    int i, s;
    char buf[DDZ_LINE_MAX];

    g->phase = DDZ_PHASE_BIDDING;
    g->landlord = -1;
    g->base = 0;
    g->mult = 1;
    g->top_bid = 0;
    g->top_seat = -1;
    g->bids_made = 0;
    g->last_seat = -1;
    g->pass_count = 0;
    g->last.type = DDZ_COMBO_NONE;
    g->last.main = 0;
    g->last.len = 0;
    g->win_side = -1;
    g->win_seat = -1;

    ddz_make_deck(deck);
    ddz_shuffle(deck, DDZ_NUM_CARDS, rng_next(&g->rng));

    for (s = 0; s < DDZ_NUM_SEATS; ++s) {
        g->n[s] = 17;
        for (i = 0; i < 17; ++i) g->hand[s][i] = deck[s * 17 + i];
        ddz_sort_cards(g->hand[s], g->n[s]);
    }
    for (i = 0; i < 3; ++i) g->bottom[i] = deck[51 + i];
    ddz_sort_cards(g->bottom, 3);

    if (g->first_bidder >= 0) {
        g->cur = g->first_bidder;
    } else {
        g->cur = (int)(rng_next(&g->rng) % DDZ_NUM_SEATS);
    }
    ++g->turn_seq;

    outbox_add(out, -1, "START %d", g->cur);

    for (s = 0; s < DDZ_NUM_SEATS; ++s) {
        game_hand_line(g, s, buf, sizeof(buf));
        outbox_add(out, s, "%s", buf);
    }
    count_line(g, buf, sizeof(buf));
    outbox_add(out, -1, "%s", buf);

    outbox_add(out, -1, "BID_TURN %d %d", g->cur, g->top_bid);
}

void game_abort(DdzGame* g)
{
    if (!g) return;
    g->phase = DDZ_PHASE_WAITING;
    g->landlord = -1;
    g->base = 0;
    g->mult = 1;
    g->cur = -1;
    g->bids_made = 0;
    g->top_bid = 0;
    g->top_seat = -1;
    g->last_seat = -1;
    g->pass_count = 0;
    g->last.type = DDZ_COMBO_NONE;
    g->last.main = 0;
    g->last.len = 0;
    g->win_side = -1;
    g->win_seat = -1;
    ++g->turn_seq;
}

/* ---------------------------------------------------------------- 叫分 */

int game_bid(DdzGame* g, int seat, int score, DdzOutbox* out)
{
    if (!g) return DDZ_ERR_INTERNAL;
    if (g->phase != DDZ_PHASE_BIDDING) return DDZ_ERR_BAD_PHASE;
    if (seat != g->cur) return DDZ_ERR_NOT_YOUR_TURN;
    if (score < 0 || score > 3) return DDZ_ERR_BAD_BID;
    if (score != 0 && score <= g->top_bid) return DDZ_ERR_BAD_BID;

    outbox_add(out, -1, "BID_DONE %d %d", seat, score);
    ++g->bids_made;

    if (score > 0) {
        g->top_bid = score;
        g->top_seat = seat;
    }

    if (score == 3) {                 /* 叫满 3 分立即成交 */
        become_landlord(g, seat, out);
        return 0;
    }

    if (g->bids_made >= DDZ_NUM_SEATS) {
        if (g->top_bid == 0) {        /* 三家全不叫：流局重发 */
            outbox_add(out, -1, "REDEAL");
            game_start(g, out);
            return 0;
        }
        become_landlord(g, g->top_seat, out);
        return 0;
    }

    g->cur = (seat + 1) % DDZ_NUM_SEATS;
    ++g->turn_seq;
    outbox_add(out, -1, "BID_TURN %d %d", g->cur, g->top_bid);
    return 0;
}

/* ---------------------------------------------------------------- 出牌 */

static void finish(DdzGame* g, int seat, DdzOutbox* out)
{
    g->phase = DDZ_PHASE_OVER;
    g->win_seat = seat;
    g->win_side = (seat == g->landlord) ? DDZ_SIDE_LANDLORD : DDZ_SIDE_FARMER;
    ++g->turn_seq;

    /* 得分 stub：base / mult 是真值，三家得分恒为 0 */
    outbox_add(out, -1, "OVER %d %d %d %d 0 0 0",
               g->win_side, seat, g->base, g->mult);
}

int game_play(DdzGame* g, int seat, const int* cards, int n, DdzOutbox* out)
{
    DdzCombo c;
    int sorted[DDZ_MAX_HAND];
    int i, m, rc;
    char buf[DDZ_LINE_MAX];

    if (!g) return DDZ_ERR_INTERNAL;
    if (g->phase != DDZ_PHASE_PLAYING) return DDZ_ERR_BAD_PHASE;
    if (seat != g->cur) return DDZ_ERR_NOT_YOUR_TURN;
    if (!cards || n < 1 || n > DDZ_MAX_HAND) return DDZ_ERR_BAD_COMBO;

    rc = ddz_validate_play(g->hand[seat], g->n[seat], cards, n,
                           (g->last_seat >= 0) ? &g->last : NULL);
    if (rc != 0) return rc;

    if (!ddz_identify_combo(cards, n, &c)) return DDZ_ERR_BAD_COMBO;

    /* ---- 以下才是真正的状态变更（校验全部通过之后） ---- */

    g->n[seat] = ddz_remove_cards(g->hand[seat], g->n[seat], cards, n);
    ddz_sort_cards(g->hand[seat], g->n[seat]);

    memcpy(sorted, cards, sizeof(int) * (size_t)n);
    ddz_sort_cards(sorted, n);

    m = snprintf(buf, sizeof(buf), "PLAYED %d %d %d %d",
                      seat, c.type, c.main, c.len);
    for (i = 0; i < n; ++i) {
        int w;
        if (m >= (int)sizeof(buf) - 1) break;
        w = snprintf(buf + m, sizeof(buf) - (size_t)m, " %d", sorted[i]);
        if (w < 0) break;
        m += w;
    }
    outbox_add(out, -1, "%s", buf);

    game_hand_line(g, seat, buf, sizeof(buf));
    outbox_add(out, seat, "%s", buf);

    if (c.type == DDZ_COMBO_BOMB || c.type == DDZ_COMBO_ROCKET) {
        g->mult *= 2;
        outbox_add(out, -1, "MULT %d", g->mult);
    }

    g->last = c;
    g->last_seat = seat;
    g->pass_count = 0;

    count_line(g, buf, sizeof(buf));
    outbox_add(out, -1, "%s", buf);

    if (g->n[seat] == 0) {
        finish(g, seat, out);
        return 0;
    }

    g->cur = (seat + 1) % DDZ_NUM_SEATS;
    ++g->turn_seq;
    outbox_add(out, -1, "TURN %d 0 %d %d %d %d",
               g->cur, g->last_seat, g->last.type, g->last.main, g->last.len);
    return 0;
}

int game_pass(DdzGame* g, int seat, DdzOutbox* out)
{
    if (!g) return DDZ_ERR_INTERNAL;
    if (g->phase != DDZ_PHASE_PLAYING) return DDZ_ERR_BAD_PHASE;
    if (seat != g->cur) return DDZ_ERR_NOT_YOUR_TURN;
    if (g->last_seat < 0) return DDZ_ERR_MUST_BEAT;   /* 首出不能过 */

    outbox_add(out, -1, "PASSED %d", seat);
    ++g->pass_count;

    if (g->pass_count >= 2) {
        /* 两家连续 PASS：由最后出牌者重新首出 */
        int lead = g->last_seat;
        g->last_seat = -1;
        g->pass_count = 0;
        g->last.type = DDZ_COMBO_NONE;
        g->last.main = 0;
        g->last.len = 0;
        g->cur = lead;
        ++g->turn_seq;
        outbox_add(out, -1, "TURN %d 1 -1 0 0 0", lead);
    } else {
        g->cur = (seat + 1) % DDZ_NUM_SEATS;
        ++g->turn_seq;
        outbox_add(out, -1, "TURN %d 0 %d %d %d %d",
                   g->cur, g->last_seat, g->last.type, g->last.main, g->last.len);
    }
    return 0;
}

int game_timeout_pass(DdzGame* g, int seat, DdzOutbox* out)
{
    if (!g) return DDZ_ERR_INTERNAL;
    if (g->phase != DDZ_PHASE_PLAYING) return DDZ_ERR_BAD_PHASE;
    if (seat != g->cur) return DDZ_ERR_NOT_YOUR_TURN;

    if (g->last_seat >= 0) {
        return game_pass(g, seat, out);
    }

    outbox_add(out, -1, "PASSED %d", seat);
    g->pass_count = 0;
    g->last.type = DDZ_COMBO_NONE;
    g->last.main = 0;
    g->last.len = 0;
    g->cur = (seat + 1) % DDZ_NUM_SEATS;
    ++g->turn_seq;
    outbox_add(out, -1, "TURN %d 1 -1 0 0 0", g->cur);
    return 0;
}

/* ---------------------------------------------------------------- 查询 */

int game_phase(const DdzGame* g)      { return g ? g->phase : DDZ_PHASE_WAITING; }
int game_turn(const DdzGame* g)       { return g ? g->cur : -1; }
int game_is_lead(const DdzGame* g)    { return (g && g->last_seat < 0) ? 1 : 0; }
unsigned game_turn_seq(const DdzGame* g) { return g ? g->turn_seq : 0u; }
int game_landlord(const DdzGame* g)   { return g ? g->landlord : -1; }
int game_base(const DdzGame* g)       { return g ? g->base : 0; }
int game_mult(const DdzGame* g)       { return g ? g->mult : 1; }
int game_top_bid(const DdzGame* g)    { return g ? g->top_bid : 0; }
int game_bids_made(const DdzGame* g)  { return g ? g->bids_made : 0; }
int game_first_bidder(const DdzGame* g) { return g ? g->first_bidder : -1; }
int game_win_side(const DdzGame* g)   { return g ? g->win_side : -1; }
int game_win_seat(const DdzGame* g)   { return g ? g->win_seat : -1; }

int game_hand_count(const DdzGame* g, int seat)
{
    if (!g || seat < 0 || seat >= DDZ_NUM_SEATS) return 0;
    return g->n[seat];
}

int game_hand(const DdzGame* g, int seat, int* out, int cap)
{
    int i, k;
    if (!g || !out || cap <= 0 || seat < 0 || seat >= DDZ_NUM_SEATS) return 0;
    k = (g->n[seat] < cap) ? g->n[seat] : cap;
    for (i = 0; i < k; ++i) out[i] = g->hand[seat][i];
    return k;
}

void game_bot_view(const DdzGame* g, int seat, DdzBotView* view)
{
    int i;
    if (!g || !view) return;
    memset(view, 0, sizeof(*view));
    view->seat = seat;
    view->hand_n = g->n[seat];
    for (i = 0; i < view->hand_n && i < DDZ_MAX_HAND; ++i) {
        view->hand[i] = g->hand[seat][i];
    }
    view->landlord = g->landlord;
    view->lead = (g->last_seat < 0) ? 1 : 0;
    if (!view->lead) view->last = g->last;
}
