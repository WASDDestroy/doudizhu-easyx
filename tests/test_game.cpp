/* ============================================================================
 *  test_game.cpp —— 状态机测试（不需要网络，直接驱动 DdzGame）
 *
 *  重点验证两件事：
 *    1. 错误码是否按 docs/03-规则说明.md §4.1 的固定顺序返回；
 *    2. 任何被拒绝的动作是否**真的没有副作用**（手牌、轮次、倍数都不变）。
 * ========================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(int cond, const char* what)
{
    if (cond) ++g_pass;
    else { ++g_fail; printf("  FAIL: %s\n", what); }
}

static int hand_of(DdzGame* g, int seat, int* out)
{
    return game_hand(g, seat, out, DDZ_MAX_HAND);
}

/* 在手里找两张点数不同的牌，用来构造非法牌型 */
static int find_two_diff_ranks(const int* h, int n, int* a, int* b)
{
    int i, j;
    for (i = 0; i < n; ++i) {
        for (j = i + 1; j < n; ++j) {
            if (ddz_card_rank(h[i]) != ddz_card_rank(h[j])) {
                *a = h[i];
                *b = h[j];
                return 1;
            }
        }
    }
    return 0;
}

/* 在手里找一对（点数相同的两张） */
static int find_pair(const int* h, int n, int* a, int* b)
{
    int i, j;
    for (i = 0; i < n; ++i) {
        for (j = i + 1; j < n; ++j) {
            if (ddz_card_rank(h[i]) == ddz_card_rank(h[j])) {
                *a = h[i];
                *b = h[j];
                return 1;
            }
        }
    }
    return 0;
}

int main(void)
{
    DdzOutbox* out = (DdzOutbox*)calloc(1, sizeof(DdzOutbox));
    DdzGame*   g;
    int i, rc;

    if (!out) { printf("oom\n"); return 1; }

    g = game_new(20240101u);
    check(g != NULL, "game_new");
    if (!g) return 1;

    /* ---------------- 开局 ---------------- */
    printf("[bidding]\n");
    game_set_first_bidder(g, 0);
    game_start(g, out);
    check(game_phase(g) == DDZ_PHASE_BIDDING, "phase is BIDDING");
    check(game_turn(g) == 0, "first bidder is seat 0");
    check(game_hand_count(g, 0) == 17, "seat0 has 17 cards");
    check(game_hand_count(g, 2) == 17, "seat2 has 17 cards");

    /* 顺序错误 / 越界 */
    outbox_reset(out);
    {
        unsigned seq0 = game_turn_seq(g);
        check(game_bid(g, 1, 1, out) == DDZ_ERR_NOT_YOUR_TURN, "not your turn to bid");
        check(game_bid(g, 0, 4, out) == DDZ_ERR_BAD_BID, "bid 4 rejected");
        check(game_turn(g) == 0, "turn unchanged after rejected bids");
        check(game_turn_seq(g) == seq0, "turn_seq unchanged after rejected bids");
    }

    /* 必须高于当前最高分 */
    check(game_bid(g, 0, 1, out) == 0, "seat0 bids 1");
    check(game_turn(g) == 1, "turn moves to seat1");
    {
        unsigned seq1 = game_turn_seq(g);
        check(game_bid(g, 1, 1, out) == DDZ_ERR_BAD_BID, "cannot bid the same score");
        check(game_turn_seq(g) == seq1, "turn_seq unchanged after duplicate-score bid");
    }
    check(game_bid(g, 1, 0, out) == 0, "seat1 passes");
    check(game_bid(g, 2, 3, out) == 0, "seat2 bids 3");
    check(game_phase(g) == DDZ_PHASE_PLAYING, "phase is PLAYING");
    check(game_landlord(g) == 2, "seat2 is landlord");
    check(game_base(g) == 3, "base == 3");
    check(game_hand_count(g, 2) == 20, "landlord has 20 cards");
    check(game_turn(g) == 2, "landlord leads");
    check(game_is_lead(g) == 1, "landlord is leading");

    /* ---------------- 出牌校验 ---------------- */
    printf("[playing]\n");
    /* 首出不能 PASS */
    outbox_reset(out);
    {
        unsigned seq_play = game_turn_seq(g);
        check(game_pass(g, 2, out) == DDZ_ERR_MUST_BEAT, "leader cannot pass");
        check(game_turn(g) == 2, "turn unchanged after must-beat");
        check(game_turn_seq(g) == seq_play, "turn_seq unchanged after must-beat");
    }

    /* 出不在手上的牌 */
    {
        int bad = 0;
        int h2[DDZ_MAX_HAND];
        int n2 = hand_of(g, 2, h2);
        /* 找一张不在地主手里的牌 */
        for (i = 0; i < DDZ_NUM_CARDS; ++i) {
            int j, owned = 0;
            for (j = 0; j < n2; ++j) if (h2[j] == i) owned = 1;
            if (!owned) { bad = i; break; }
        }
        unsigned seq_before = game_turn_seq(g);
        check(game_play(g, 2, &bad, 1, out) == DDZ_ERR_CARD_NOT_OWNED, "card not owned");
        check(game_hand_count(g, 2) == 20, "hand unchanged after not-owned");
        check(game_turn_seq(g) == seq_before, "turn_seq unchanged after not-owned");
    }

    /* 打两张不同点数的牌 -> 2001 */
    {
        int a = 0, b = 0;
        int h2[DDZ_MAX_HAND];
        int n2 = hand_of(g, 2, h2);
        if (find_two_diff_ranks(h2, n2, &a, &b)) {
            int two[2];
            two[0] = a;
            two[1] = b;
            check(game_play(g, 2, two, 2, out) == DDZ_ERR_BAD_COMBO, "two odd cards is BAD_COMBO");
            check(game_hand_count(g, 2) == 20, "hand unchanged after bad combo");
        }
    }

    /* 地主出最小的一张 */
    {
        int h2[DDZ_MAX_HAND];
        int one;
        unsigned seq_before = game_turn_seq(g);
        hand_of(g, 2, h2);
        one = h2[0];
        check(game_play(g, 2, &one, 1, out) == 0, "landlord plays a single");
        check(game_hand_count(g, 2) == 19, "landlord now has 19");
        check(game_turn(g) == 0, "turn moves to seat0");
        check(game_is_lead(g) == 0, "seat0 is not leading");
        check(game_turn_seq(g) == seq_before + 1u, "turn_seq increments on play");
    }

    /* 压不过：出两张不同点数（非法）已测；这里测「牌型不同不能压」 */
    {
        int h0[DDZ_MAX_HAND];
        int n0 = hand_of(g, 0, h0);
        int a = 0, b = 0;
        if (find_pair(h0, n0, &a, &b)) {
            int two[2];
            two[0] = a;
            two[1] = b;
            rc = game_play(g, 0, two, 2, out);
            check(rc == DDZ_ERR_CANNOT_BEAT, "pair cannot beat single");
            check(game_hand_count(g, 0) == n0, "hand unchanged after cannot-beat");
        }
    }

    /* 正常的过牌流程：连续两家 PASS 后由最后出牌者重新首出 */
    check(game_pass(g, 0, out) == 0, "seat0 passes");
    check(game_pass(g, 1, out) == 0, "seat1 passes");
    check(game_turn(g) == 2, "lead returns to landlord");
    check(game_is_lead(g) == 1, "landlord leads again after two passes");
    {
        char buf[DDZ_LINE_MAX];
        int found = 0;
        for (i = 0; i < out->n; ++i) {
            if (strncmp(out->line[i], "TURN 2 1 ", 9) == 0) found = 1;
        }
        check(found, "TURN with lead=1 was emitted after two passes");
        (void)buf;
    }

    /* 首出手动 PASS 仍被拒绝，但超时 PASS (game_timeout_pass) 可将首出权移交下一家 */
    {
        unsigned seq_lead = game_turn_seq(g);
        check(game_pass(g, 2, out) == DDZ_ERR_MUST_BEAT, "manual pass on lead still returns MUST_BEAT");
        check(game_turn_seq(g) == seq_lead, "turn_seq unchanged after rejected lead pass");

        outbox_reset(out);
        check(game_timeout_pass(g, 2, out) == 0, "game_timeout_pass succeeds on lead");
        check(game_hand_count(g, 2) == 19, "hand unchanged after lead timeout pass");
        check(game_turn(g) == 0, "turn advances to seat0 after lead timeout pass");
        check(game_is_lead(g) == 1, "next seat receives lead=1 after lead timeout pass");
        check(game_turn_seq(g) == seq_lead + 1u, "turn_seq increments on lead timeout pass");
        check(out->n == 2 &&
              strcmp(out->line[0], "PASSED 2") == 0 &&
              strcmp(out->line[1], "TURN 0 1 -1 0 0 0") == 0,
              "game_timeout_pass emits PASSED 2 and TURN 0 1 -1 0 0 0");
    }

    /* ---------------- 叫分：全不叫应流局重发 ---------------- */
    printf("[redeal]\n");
    game_start(g, out);
    game_set_first_bidder(g, 0);
    game_abort(g);
    game_start(g, out);
    check(game_phase(g) == DDZ_PHASE_BIDDING, "restarted");
    {
        int t = game_turn(g);
        check(game_bid(g, t, 0, out) == 0, "pass 1");
        t = game_turn(g);
        check(game_bid(g, t, 0, out) == 0, "pass 2");
        t = game_turn(g);
        check(game_bid(g, t, 0, out) == 0, "pass 3");
        check(game_phase(g) == DDZ_PHASE_BIDDING, "redeal keeps BIDDING");
        check(game_bids_made(g) == 0, "bids reset after redeal");
        check(game_hand_count(g, 0) == 17, "new deal has 17 cards");
    }

    /* ---------------- 通用合法性：解出来的一手必须能打 ---------------- */
    printf("[sanity]\n");
    game_set_first_bidder(g, -1);
    {
        int j;
        for (j = 0; j < 200; ++j) {
            game_abort(g);
            game_start(g, out);
            {
                int t = game_turn(g);
                game_bid(g, t, 3, out);
            }
            check(game_phase(g) == DDZ_PHASE_PLAYING, "bid 3 starts playing");

            /* 让地主一直用 hint 出牌，直到有人出完 */
            {
                int guard = 0;
                while (game_phase(g) == DDZ_PHASE_PLAYING && guard++ < 500) {
                    int seat = game_turn(g);
                    DdzBotView v;
                    int cards[DDZ_MAX_HAND];
                    int n;

                    game_bot_view(g, seat, &v);
                    n = ddz_bot_decide(&v, cards, DDZ_MAX_HAND);
                    if (n > 0) {
                        if (game_play(g, seat, cards, n, out) != 0) {
                            check(0, "bot play rejected by game_play");
                            break;
                        }
                    } else {
                        if (game_pass(g, seat, out) != 0) {
                            check(0, "bot pass rejected by game_play");
                            break;
                        }
                    }
                    outbox_reset(out);
                }
                check(game_phase(g) == DDZ_PHASE_OVER, "round finished");
                check(game_win_side(g) == DDZ_SIDE_FARMER || game_win_side(g) == DDZ_SIDE_LANDLORD,
                      "winner side valid");
                check(game_mult(g) >= 1, "multiplier at least 1");
            }
        }
    }

    game_free(g);
    free(out);

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
