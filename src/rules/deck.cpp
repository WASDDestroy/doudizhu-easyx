/* ============================================================================
 *  deck.cpp —— 一副牌与洗牌
 *
 *  可复现性要求：同一个 seed 必须发同一局牌。服务端每局把 seed 打进日志，
 *  出问题时能原样重放。
 * ========================================================================== */
#include "ddz_rules.h"

void ddz_make_deck(int* deck)
{
    int i;
    if (!deck) return;
    for (i = 0; i < DDZ_NUM_CARDS; ++i) deck[i] = i;
}

void ddz_shuffle(int* deck, int n, unsigned seed)
{
    unsigned s = seed ? seed : 2463534242u;
    int i;

    if (!deck || n < 2) return;

    for (i = n - 1; i > 0; --i) {
        int j;
        int t;
        /* xorshift32 */
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        j = (int)(s % (unsigned)(i + 1));
        t = deck[i];
        deck[i] = deck[j];
        deck[j] = t;
    }
}
