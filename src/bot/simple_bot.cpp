/* ============================================================================
 *  simple_bot.cpp —— 约 100 行的最小可用 AI（作业够用）
 *
 *  叫分：看手牌强度的粗估（王/2/炸弹），不叫得比当前最高分低。
 *  出牌：能压就压最小的，压不了就 PASS；不为压牌提前拆炸弹。
 * ========================================================================== */
#include "ddz_bot.h"

#include <cstring>

static void count_ranks(const DdzBotView* v, int cnt[15])
{
    int i;
    std::memset(cnt, 0, sizeof(int) * 15);
    for (i = 0; i < v->hand_n; ++i) ++cnt[ddz_card_rank(v->hand[i])];
}

int ddz_bot_bid(const DdzBotView* v, int top_bid, int is_last)
{
    int cnt[15];
    int jokers = 0, twos, bombs = 0, r, s = 0;

    if (!v) return 0;
    count_ranks(v, cnt);

    jokers = cnt[13] + cnt[14];
    twos   = cnt[12];
    for (r = 0; r < 13; ++r) {
        if (cnt[r] == 4) ++bombs;
    }

    if (jokers >= 2)      s = 3;
    else if (bombs > 0)   s = 2;
    else if (jokers == 1) s = 1;
    else if (twos >= 2)   s = 1;

    if (s > top_bid) return s;

    /* 兜底：如果说我是最后一个叫分的，且没人叫，就叫 1 分，
       否则三家全不叫会无限流局（三个 bot 互打时尤其明显）。 */
    if (is_last && top_bid == 0) return 1;

    return 0;
}

int ddz_bot_decide(const DdzBotView* v, int* out, int cap)
{
    int n;

    if (!v || !out || cap <= 0) return 0;

    if (v->lead) {
        /* 首出：交给 hint 出最小的一张 */
        n = ddz_hint(v->hand, v->hand_n, NULL, out, cap);
        return (n > 0) ? n : 0;
    }

    n = ddz_hint(v->hand, v->hand_n, &v->last, out, cap);
    if (n <= 0) return 0;

    /* 别为了压一手小牌把炸弹拆了：手牌还多的时候，非同类压制不用炸弹 */
    {
        DdzCombo c;
        if (ddz_identify_combo(out, n, &c)) {
            int is_nuke = (c.type == DDZ_COMBO_BOMB || c.type == DDZ_COMBO_ROCKET);
            int same    = (c.type == v->last.type && c.len == v->last.len);
            if (is_nuke && !same && v->hand_n > 8) return 0;
        }
    }
    return n;
}
