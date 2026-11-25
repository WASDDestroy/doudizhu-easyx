/* ============================================================================
 *  test_combo.cpp —— 牌型层表驱动单测
 *
 *  验收标准来自 docs/03-规则说明.md §9。
 *  用法：build.bat test  然后  build\test_combo.exe
 * ========================================================================== */
#include <cstdio>
#include <cstring>

#include "ddz_rules.h"

static int g_pass = 0;
static int g_fail = 0;

static void ok(int cond, const char* what)
{
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("  FAIL: %s\n", what);
    }
}

/* 期望某种牌型；type < 0 表示期望非法 */
static void expect_type(const int* cards, int n, int want_type, int want_main,
                        const char* what)
{
    DdzCombo c;
    std::memset(&c, 0, sizeof(c));
    int got = ddz_identify_combo(cards, n, &c);

    if (want_type < 0) {
        if (got) {
            ++g_fail;
            std::printf("  FAIL: %s (expected illegal, got type=%d main=%d)\n",
                        what, c.type, c.main);
        } else {
            ++g_pass;
        }
        return;
    }
    if (!got) {
        ++g_fail;
        std::printf("  FAIL: %s (expected type=%d, got illegal)\n", what, want_type);
        return;
    }
    if (c.type != want_type || c.main != want_main || c.len != n) {
        ++g_fail;
        std::printf("  FAIL: %s (expected t=%d m=%d, got t=%d m=%d len=%d)\n",
                    what, want_type, want_main, c.type, c.main, c.len);
        return;
    }
    ++g_pass;
}

static void test_identify(void)
{
    std::printf("[identify]\n");

    { int c[] = {0};                        expect_type(c, 1, DDZ_COMBO_SINGLE, 0, "single 3"); }
    { int c[] = {0, 13};                    expect_type(c, 2, DDZ_COMBO_PAIR, 0, "pair of 3"); }
    { int c[] = {0, 1};                     expect_type(c, 2, -1, 0, "two different singles"); }
    { int c[] = {0, 13, 26};                expect_type(c, 3, DDZ_COMBO_TRIPLE, 0, "triple 3"); }
    { int c[] = {0, 13, 26, 53};            expect_type(c, 4, DDZ_COMBO_TRIPLE_ONE, 0, "triple+big joker"); }
    { int c[] = {0, 13, 26, 1, 14};         expect_type(c, 5, DDZ_COMBO_TRIPLE_TWO, 0, "triple+pair"); }
    { int c[] = {0, 13, 26, 1, 2};          expect_type(c, 5, -1, 0, "triple+two singles"); }
    { int c[] = {0, 1, 2, 3, 4};            expect_type(c, 5, DDZ_COMBO_STRAIGHT, 0, "straight 34567"); }
    { int c[] = {0, 1, 2, 3};               expect_type(c, 4, -1, 0, "straight too short"); }
    { int c[] = {8, 9, 10, 11, 12};         expect_type(c, 5, -1, 0, "straight with 2"); }
    { int c[] = {11, 12, 0, 1, 2};          expect_type(c, 5, -1, 0, "A2345 not allowed"); }
    { int c[] = {7, 8, 9, 10, 11};          expect_type(c, 5, DDZ_COMBO_STRAIGHT, 7, "straight 10JQKA"); }
    { int c[] = {0, 13, 26, 39};            expect_type(c, 4, DDZ_COMBO_BOMB, 0, "bomb 3"); }
    { int c[] = {52, 53};                   expect_type(c, 2, DDZ_COMBO_ROCKET, 0, "rocket"); }
    { int c[] = {0, 0};                     expect_type(c, 2, -1, 0, "duplicate card id"); }
    { int c[] = {3, 16, 29, 42, 4, 17, 30, 43, 5, 18, 31};  /* 3..5 各 4 张，非顺 */
      expect_type(c, 11, -1, 0, "straight with duplicate ranks"); }
    /* 12 张最长顺子 3..A */
    { int c[] = {0,1,2,3,4,5,6,7,8,9,10,11};
      expect_type(c, 12, DDZ_COMBO_STRAIGHT, 0, "longest straight"); }
    /* 三带二带一对王是不存在的（王炸是两张不同的王） */
    { int c[] = {0, 13, 26, 52, 53};        expect_type(c, 5, -1, 0, "triple + rocket"); }

    /* 连对：至少 3 对、连续、不含 2/王 */
    { int c[] = {0,13,1,14,2,15};           expect_type(c, 6, DDZ_COMBO_STRAIGHT_PAIR, 0, "连对 334455"); }
    { int c[] = {0,13,1,14};                expect_type(c, 4, -1, 0, "连对 only 2 pairs"); }
    { int c[] = {0,13,1,14,2,15,3,16};      expect_type(c, 8, DDZ_COMBO_STRAIGHT_PAIR, 0, "连对 33445566"); }
    { int c[] = {9,22,10,23,11,24};         expect_type(c, 6, DDZ_COMBO_STRAIGHT_PAIR, 9, "连对 QQKKAA"); }
    { int c[] = {11,24,12,25,0,13};         expect_type(c, 6, -1, 0, "连对 cannot contain 2"); }
    { int c[] = {0,13,1,14,3,16};           expect_type(c, 6, -1, 0, "连对 with a gap"); }
    { int c[] = {0,13,1,14,2,15,3,16,4,17}; expect_type(c, 10, DDZ_COMBO_STRAIGHT_PAIR, 0, "连对 5 pairs"); }
    { int c[] = {10,23,11,24,12,25};
      expect_type(c, 6, -1, 0, "连对 with pair of 2s"); }
}

static void test_beat(void)
{
    std::printf("[can_beat]\n");

    DdzCombo single5 = {DDZ_COMBO_SINGLE, 2, 1};
    DdzCombo single6 = {DDZ_COMBO_SINGLE, 3, 1};
    DdzCombo singleA = {DDZ_COMBO_SINGLE, 11, 1};
    DdzCombo singleA2 = {DDZ_COMBO_SINGLE, 11, 1};
    DdzCombo pair6 = {DDZ_COMBO_PAIR, 3, 2};
    DdzCombo bomb3 = {DDZ_COMBO_BOMB, 0, 4};
    DdzCombo bomb4 = {DDZ_COMBO_BOMB, 1, 4};
    DdzCombo rocket = {DDZ_COMBO_ROCKET, 0, 2};
    DdzCombo st5 = {DDZ_COMBO_STRAIGHT, 0, 5};
    DdzCombo st6 = {DDZ_COMBO_STRAIGHT, 0, 6};
    DdzCombo sp3 = {DDZ_COMBO_STRAIGHT_PAIR, 0, 6};
    DdzCombo sp4 = {DDZ_COMBO_STRAIGHT_PAIR, 1, 6};
    DdzCombo spLong = {DDZ_COMBO_STRAIGHT_PAIR, 0, 8};

    ok(ddz_can_beat(&single6, &single5) == 1, "6 beats 5");
    ok(ddz_can_beat(&single5, &single6) == 0, "5 cannot beat 6");
    ok(ddz_can_beat(&singleA, &singleA2) == 0, "A cannot beat A (must be strictly greater)");
    ok(ddz_can_beat(&pair6, &single5) == 0, "pair cannot beat single");
    ok(ddz_can_beat(&bomb3, &pair6) == 1, "bomb beats pair");
    ok(ddz_can_beat(&bomb4, &bomb3) == 1, "bigger bomb beats bomb");
    ok(ddz_can_beat(&bomb3, &bomb4) == 0, "smaller bomb cannot beat bomb");
    ok(ddz_can_beat(&rocket, &bomb4) == 1, "rocket beats bomb");
    ok(ddz_can_beat(&bomb4, &rocket) == 0, "nothing beats rocket");
    ok(ddz_can_beat(&single5, &bomb3) == 0, "single cannot beat bomb");
    ok(ddz_can_beat(&st6, &st5) == 0, "6-card straight cannot beat 5-card straight");
    ok(ddz_can_beat(&single5, NULL) == 1, "lead: anything legal is fine");
    ok(ddz_can_beat(&sp4, &sp3) == 1, "higher 连对 beats lower 连对");
    ok(ddz_can_beat(&sp3, &sp4) == 0, "lower 连对 cannot beat higher");
    ok(ddz_can_beat(&spLong, &sp3) == 0, "longer 连对 cannot beat shorter");
    ok(ddz_can_beat(&bomb3, &sp3) == 1, "bomb beats 连对");
    ok(ddz_can_beat(&sp3, &bomb3) == 0, "连对 cannot beat bomb");
    ok(ddz_can_beat(&rocket, &sp3) == 1, "rocket beats 连对");
    ok(ddz_can_beat(&sp3, &st5) == 0, "连对 cannot beat straight");
}

static void test_validate(void)
{
    std::printf("[validate_play]\n");

    int hand[] = {0, 1, 13, 26};
    DdzCombo last5 = {DDZ_COMBO_SINGLE, 2, 1};
    int c1[] = {0};
    int c2[] = {5};          /* 不在手上 */
    int c3[] = {0, 1};       /* 不是对子 */
    int c4[] = {13, 26};     /* 一对 3，能压单 5 吗？不能（类型不同） */
    int c5[] = {0, 0};       /* 手上只有一张 0 */

    ok(ddz_validate_play(hand, 4, c1, 1, NULL) == DDZ_OK, "own single, lead");
    ok(ddz_validate_play(hand, 4, c2, 1, NULL) == DDZ_ERR_CARD_NOT_OWNED, "card not owned");
    ok(ddz_validate_play(hand, 4, c3, 2, NULL) == DDZ_ERR_BAD_COMBO, "bad combo");
    ok(ddz_validate_play(hand, 4, c4, 2, &last5) == DDZ_ERR_CANNOT_BEAT, "pair vs single");
    ok(ddz_validate_play(hand, 4, c5, 2, NULL) == DDZ_ERR_CARD_NOT_OWNED, "duplicate beyond hand");
    ok(ddz_validate_play(hand, 4, c1, 1, NULL) == DDZ_OK, "array untouched after failures");
}

static void test_hint(void)
{
    std::printf("[hint]\n");

    int hand[] = {0, 13, 5, 18, 31, 44, 9, 22};   /* 3,3,8,8,8,8,10,10(z?) */
    int out[8];
    DdzCombo lastSingle = {DDZ_COMBO_SINGLE, 2, 1};   /* 要压一张 5 */
    int n = ddz_hint(hand, 8, &lastSingle, out, 8);
    ok(n > 0, "hint found something for single");
    if (n > 0) {
        DdzCombo c;
        ok(ddz_identify_combo(out, n, &c) == 1, "hint result is a legal combo");
        ok(ddz_can_beat(&c, &lastSingle) == 1, "hint result beats last");
    }

    /* 手里只有 3,3 时压不了单 5，应返回 0 */
    int small[] = {0, 13};
    ok(ddz_hint(small, 2, &lastSingle, out, 8) == 0, "no way to beat 5 with only 3s");

    /* 首出返回一张 */
    ok(ddz_hint(hand, 8, NULL, out, 8) == 1, "lead hint returns one card");

    /* 连对提示：手里 44 55 66，应压 334455 */
    {
        int pairHand[] = {1, 14, 2, 15, 3, 16, 7, 20};
        DdzCombo lastPairs = {DDZ_COMBO_STRAIGHT_PAIR, 0, 6};
        int n = ddz_hint(pairHand, 8, &lastPairs, out, 8);
        DdzCombo c;
        ok(n == 6, "hint finds same-length 连对");
        ok(n == 6 && ddz_identify_combo(out, n, &c) == 1 &&
           c.type == DDZ_COMBO_STRAIGHT_PAIR && c.main == 1,
           "hint 连对 is higher");
        ok(n > 0 && ddz_can_beat(&c, &lastPairs) == 1, "hint 连对 beats last");
    }

    /* 同样大的连对压不过，且手里没有炸弹/王炸 → 0 */
    {
        int same[] = {0, 13, 1, 14, 2, 15};
        DdzCombo lastPairs = {DDZ_COMBO_STRAIGHT_PAIR, 0, 6};
        ok(ddz_hint(same, 6, &lastPairs, out, 8) == 0, "same 连对 cannot be beaten");
    }

    /* 王炸不可被任何牌压：即使手里有炸弹+王炸也应返回 0 */
    {
        int nukeHand[] = {0, 13, 26, 39, 52, 53};
        DdzCombo rocket = {DDZ_COMBO_ROCKET, 0, 2};
        ok(ddz_hint(nukeHand, 6, &rocket, out, 8) == 0, "rocket cannot be beaten by hint");
    }
}

int main(void)
{
    test_identify();
    test_beat();
    test_validate();
    test_hint();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
