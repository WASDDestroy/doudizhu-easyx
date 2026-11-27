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

/* 期望 hint 给出的牌确实是指定牌型，且能压过 last */
static void expect_hint(const int* hand, int hn, const DdzCombo* last,
                        int want_type, const char* what)
{
    int out[DDZ_MAX_HAND];
    DdzCombo c;
    int n = ddz_hint(hand, hn, last, out, DDZ_MAX_HAND);

    if (n <= 0) {
        ++g_fail;
        std::printf("  FAIL: %s (hint returned nothing)\n", what);
        return;
    }
    if (!ddz_identify_combo(out, n, &c)) {
        ++g_fail;
        std::printf("  FAIL: %s (hint result is illegal)\n", what);
        return;
    }
    if (c.type != want_type || !ddz_can_beat(&c, last)) {
        ++g_fail;
        std::printf("  FAIL: %s (hint t=%d main=%d len=%d, cannot beat)\n",
                    what, c.type, c.main, c.len);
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

    /* ---------------- 连对 ---------------- */
    { int c[] = {0, 13, 1, 14, 2, 15};
      expect_type(c, 6, DDZ_COMBO_PAIR_STRAIGHT, 0, "pair straight 334455"); }
    { int c[] = {9, 22, 10, 23, 11, 24};
      expect_type(c, 6, DDZ_COMBO_PAIR_STRAIGHT, 9, "pair straight 99TTJJ"); }
    { int c[] = {0, 13, 1, 14};
      expect_type(c, 4, -1, 0, "pair straight needs 3 pairs"); }
    { int c[] = {0, 13, 2, 15, 3, 16};
      expect_type(c, 6, -1, 0, "pair straight with a gap"); }
    { int c[] = {10, 23, 11, 24, 12, 37};
      expect_type(c, 6, -1, 0, "pair straight with 2"); }
    { int c[] = {0, 13, 1, 14, 2, 15, 3, 16, 4, 17,
                 5, 18, 6, 19, 7, 20, 8, 21, 9, 22};
      expect_type(c, 20, DDZ_COMBO_PAIR_STRAIGHT, 0, "longest pair straight 3..Q"); }

    /* ---------------- 飞机（纯三顺 / 带单 / 带对） ---------------- */
    { int c[] = {0, 13, 26, 1, 14, 27};
      expect_type(c, 6, DDZ_COMBO_AIRPLANE, 0, "airplane 333444"); }
    { int c[] = {9, 22, 35, 10, 23, 36, 11, 24, 37};
      expect_type(c, 9, DDZ_COMBO_AIRPLANE, 9, "airplane 999TTTJJJ"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 28,
                 3, 16, 29, 4, 17, 30, 5, 18, 31};
      expect_type(c, 18, DDZ_COMBO_AIRPLANE, 0, "longest airplane 3..8"); }
    { int c[] = {0, 13, 26, 2, 15, 28};
      expect_type(c, 6, -1, 0, "airplane with a gap"); }
    { int c[] = {11, 24, 37, 12, 25, 38};
      expect_type(c, 6, -1, 0, "airplane body cannot contain 2"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15};
      expect_type(c, 8, DDZ_COMBO_AIRPLANE_ONE, 0, "airplane + pair as two singles"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 52, 53};
      expect_type(c, 8, DDZ_COMBO_AIRPLANE_ONE, 0, "airplane + two jokers"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 3, 16};
      expect_type(c, 10, DDZ_COMBO_AIRPLANE_TWO, 0, "airplane 333444 + 55 66"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 28, 3, 16, 29};
      expect_type(c, 12, DDZ_COMBO_AIRPLANE, 0, "four triples must stay a pure airplane"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 28, 3, 16, 29, 4, 17, 30};
      expect_type(c, 15, DDZ_COMBO_AIRPLANE, 0, "five triples must stay a pure airplane"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 28, 4, 17, 30};
      expect_type(c, 12, DDZ_COMBO_AIRPLANE_ONE, 0, "airplane + three same-rank wings"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 3, 16, 4, 17};
      expect_type(c, 12, -1, 0, "three pairs cannot wing a two-triple airplane"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 28, 41};
      expect_type(c, 10, -1, 0, "four-of-a-kind cannot be two wing pairs"); }
    { int c[] = {0, 13, 26, 39, 1, 14, 27, 2};
      expect_type(c, 8, -1, 0, "fourth card of a body rank cannot be a wing"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 28,
                 3, 16, 29, 4, 17, 5, 18};
      expect_type(c, 16, DDZ_COMBO_AIRPLANE_ONE, 0, "four-triple airplane + four singles"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 28, 3, 16, 4, 17, 5, 18};
      expect_type(c, 15, DDZ_COMBO_AIRPLANE_TWO, 0, "three-triple airplane + three pairs"); }
    { int c[] = {0, 13, 26, 1, 14, 27, 2, 15, 28, 3, 16, 29,
                 4, 17, 5, 18, 6, 19, 7, 20};
      expect_type(c, 20, DDZ_COMBO_AIRPLANE_TWO, 0, "longest airplane + four pairs"); }

    /* ---------------- 四带二 ---------------- */
    { int c[] = {0, 13, 26, 39, 1, 2};
      expect_type(c, 6, DDZ_COMBO_FOUR_TWO, 0, "four 3s + 4 5"); }
    { int c[] = {0, 13, 26, 39, 1, 14};
      expect_type(c, 6, DDZ_COMBO_FOUR_TWO, 0, "four 3s + a pair as two singles"); }
    { int c[] = {0, 13, 26, 39, 52, 53};
      expect_type(c, 6, DDZ_COMBO_FOUR_TWO, 0, "four 3s + both jokers"); }
    { int c[] = {1, 14, 27, 40, 0, 2};
      expect_type(c, 6, DDZ_COMBO_FOUR_TWO, 1, "four 4s + 3 5"); }
    { int c[] = {12, 25, 38, 51, 0, 1};
      expect_type(c, 6, DDZ_COMBO_FOUR_TWO, 12, "four 2s + 3 4"); }
    { int c[] = {0, 13, 26, 39, 1};
      expect_type(c, 5, -1, 0, "four + one single is not 四带二"); }
    { int c[] = {0, 13, 26, 39, 1, 2, 3};
      expect_type(c, 7, -1, 0, "four + three singles is illegal"); }
    { int c[] = {0, 13, 26, 39, 1, 14, 2, 15};
      expect_type(c, 8, -1, 0, "four + two pairs (8 cards) is not supported"); }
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
    DdzCombo ps3 = {DDZ_COMBO_PAIR_STRAIGHT, 0, 6};
    DdzCombo ps4 = {DDZ_COMBO_PAIR_STRAIGHT, 1, 6};
    DdzCombo ps4long = {DDZ_COMBO_PAIR_STRAIGHT, 0, 8};
    DdzCombo air3 = {DDZ_COMBO_AIRPLANE, 0, 6};
    DdzCombo air4 = {DDZ_COMBO_AIRPLANE, 1, 6};
    DdzCombo airOne = {DDZ_COMBO_AIRPLANE_ONE, 0, 8};
    DdzCombo airOne4 = {DDZ_COMBO_AIRPLANE_ONE, 1, 8};
    DdzCombo airTwo = {DDZ_COMBO_AIRPLANE_TWO, 0, 10};
    DdzCombo airPure12 = {DDZ_COMBO_AIRPLANE, 0, 12};
    DdzCombo airOne12 = {DDZ_COMBO_AIRPLANE_ONE, 0, 12};
    DdzCombo fourTwo3 = {DDZ_COMBO_FOUR_TWO, 0, 6};
    DdzCombo fourTwo4 = {DDZ_COMBO_FOUR_TWO, 1, 6};
    DdzCombo tripleTwo = {DDZ_COMBO_TRIPLE_TWO, 0, 5};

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
    ok(ddz_can_beat(&ps4, &ps3) == 1, "445566 beats 334455");
    ok(ddz_can_beat(&ps3, &ps4) == 0, "334455 cannot beat 445566");
    ok(ddz_can_beat(&ps4long, &ps3) == 0, "4-pair straight cannot beat 3-pair straight");
    ok(ddz_can_beat(&air4, &air3) == 1, "444555 beats 333444");
    ok(ddz_can_beat(&air3, &air4) == 0, "333444 cannot beat 444555");
    ok(ddz_can_beat(&airOne, &air3) == 0, "airplane+singles cannot beat pure airplane");
    ok(ddz_can_beat(&airOne4, &airOne) == 1, "bigger airplane+singles beats smaller same length");
    ok(ddz_can_beat(&airOne12, &airPure12) == 0, "same 12 cards but different airplane variant");
    ok(ddz_can_beat(&airTwo, &airOne) == 0, "airplane+pair is a different type");
    ok(ddz_can_beat(&bomb3, &airTwo) == 1, "bomb beats airplane+pair");
    ok(ddz_can_beat(&airTwo, &bomb3) == 0, "airplane cannot beat bomb");
    ok(ddz_can_beat(&single5, NULL) == 1, "lead: anything legal is fine");
    ok(ddz_can_beat(&bomb3, &ps3) == 1, "bomb beats 连对");
    ok(ddz_can_beat(&ps3, &bomb3) == 0, "连对 cannot beat bomb");
    ok(ddz_can_beat(&rocket, &ps3) == 1, "rocket beats 连对");
    ok(ddz_can_beat(&ps3, &st5) == 0, "连对 cannot beat straight");

    ok(ddz_can_beat(&fourTwo4, &fourTwo3) == 1, "bigger 四带二 beats smaller");
    ok(ddz_can_beat(&fourTwo3, &fourTwo4) == 0, "smaller 四带二 cannot beat bigger");
    ok(ddz_can_beat(&fourTwo3, &fourTwo3) == 0, "same 四带二 cannot beat itself");
    ok(ddz_can_beat(&fourTwo3, &tripleTwo) == 0, "四带二 cannot beat 三带二");
    ok(ddz_can_beat(&tripleTwo, &fourTwo3) == 0, "三带二 cannot beat 四带二");
    ok(ddz_can_beat(&bomb3, &fourTwo3) == 1, "bomb beats 四带二");
    ok(ddz_can_beat(&fourTwo3, &bomb3) == 0, "四带二 cannot beat bomb");
    ok(ddz_can_beat(&rocket, &fourTwo3) == 1, "rocket beats 四带二");
    ok(ddz_can_beat(&fourTwo3, &ps3) == 0, "四带二 and 连对 are different types");
    ok(ddz_can_beat(&fourTwo3, NULL) == 1, "lead: 四带二 is playable");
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

    /* 连对：同长度才能比，且必须 strictly greater */
    {
        int handPS[] = {0, 13, 1, 14, 2, 15, 3, 16};
        DdzCombo lastPS = {DDZ_COMBO_PAIR_STRAIGHT, 0, 6};
        int psBeat[] = {1, 14, 2, 15, 3, 16};
        int psSame[] = {0, 13, 1, 14, 2, 15};

        ok(ddz_validate_play(handPS, 8, psBeat, 6, &lastPS) == DDZ_OK,
           "445566 beats 334455");
        ok(ddz_validate_play(handPS, 8, psSame, 6, &lastPS) == DDZ_ERR_CANNOT_BEAT,
           "334455 cannot beat 334455");
    }

    /* 四带二：6 张，比四张的 rank；同样大压不过 */
    {
        int handFT[] = {0, 13, 26, 39, 1, 14, 27, 40, 2, 5};
        DdzCombo lastFT = {DDZ_COMBO_FOUR_TWO, 0, 6};
        int ftBeat[] = {1, 14, 27, 40, 0, 2};
        int ftSame[] = {0, 13, 26, 39, 1, 2};

        ok(ddz_validate_play(handFT, 10, ftBeat, 6, &lastFT) == DDZ_OK,
           "4444+35 beats 3333+45");
        ok(ddz_validate_play(handFT, 10, ftSame, 6, &lastFT) == DDZ_ERR_CANNOT_BEAT,
           "3333+45 cannot beat 3333+45");
    }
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

    /* ---- 新增牌型的提示 ---- */
    {
        int handPS[] = {1, 14, 2, 15, 3, 16, 8, 21};     /* 44 55 66 99 */
        DdzCombo lastPS = {DDZ_COMBO_PAIR_STRAIGHT, 0, 6};
        expect_hint(handPS, 8, &lastPS, DDZ_COMBO_PAIR_STRAIGHT,
                    "hint pair straight 445566");
    }
    {
        int handAir[] = {1, 14, 27, 2, 15, 28, 8, 21};   /* 444 555 99 */
        DdzCombo lastAir = {DDZ_COMBO_AIRPLANE, 0, 6};
        expect_hint(handAir, 8, &lastAir, DDZ_COMBO_AIRPLANE,
                    "hint airplane 444555");
    }
    {
        int handAO[] = {1, 14, 27, 2, 15, 28, 3, 16, 29, 8};
        DdzCombo lastAO = {DDZ_COMBO_AIRPLANE_ONE, 0, 8};
        expect_hint(handAO, 10, &lastAO, DDZ_COMBO_AIRPLANE_ONE,
                    "hint airplane + singles");
    }
    {
        int handAT[] = {1, 14, 27, 2, 15, 28, 3, 16, 4, 17, 8, 21};
        DdzCombo lastAT = {DDZ_COMBO_AIRPLANE_TWO, 0, 10};
        expect_hint(handAT, 12, &lastAT, DDZ_COMBO_AIRPLANE_TWO,
                    "hint airplane + pairs");
    }
    {
        int bombHand[] = {0, 13, 26, 39, 8};             /* 3333 + 9 */
        DdzCombo lastAir = {DDZ_COMBO_AIRPLANE, 1, 6};
        expect_hint(bombHand, 5, &lastAir, DDZ_COMBO_BOMB,
                    "hint falls back to bomb vs airplane");
    }
    {
        int handFT[] = {0, 13, 26, 39, 1, 14, 27, 40, 2, 5};  /* 3333 4444 5 6 */
        DdzCombo lastFT = {DDZ_COMBO_FOUR_TWO, 0, 6};
        expect_hint(handFT, 10, &lastFT, DDZ_COMBO_FOUR_TWO,
                    "hint 四带二 4444 + two kickers");
    }
    {
        int handFT[] = {0, 13, 26, 39, 2, 5};            /* 没有更大的四张，但有炸弹 */
        DdzCombo lastFT = {DDZ_COMBO_FOUR_TWO, 1, 6};
        expect_hint(handFT, 6, &lastFT, DDZ_COMBO_BOMB,
                    "hint falls back to bomb vs 四带二");
    }
    {
        int noFT[] = {0, 13, 1, 14, 2, 15};              /* 对子多，但没有四张 */
        DdzCombo lastFT = {DDZ_COMBO_FOUR_TWO, 1, 6};
        ok(ddz_hint(noFT, 6, &lastFT, out, 8) == 0,
           "no quad, no bomb: 四带二 cannot be beaten -> hint returns 0");
    }

    /* 同样大的连对压不过，且手里没有炸弹/王炸 → 0 */
    {
        int same[] = {0, 13, 1, 14, 2, 15};
        DdzCombo lastPairs = {DDZ_COMBO_PAIR_STRAIGHT, 0, 6};
        ok(ddz_hint(same, 6, &lastPairs, out, 8) == 0, "same 连对 cannot be beaten");
    }

    /* 王炸不可被任何牌压：即使手里有炸弹+王炸也应返回 0 */
    {
        int nukeHand[] = {0, 13, 26, 39, 52, 53};
        DdzCombo rocket = {DDZ_COMBO_ROCKET, 0, 2};
        ok(ddz_hint(nukeHand, 6, &rocket, out, 8) == 0, "rocket cannot be beaten by hint");
    }
    {
        int rocketHand[] = {52, 53, 0};
        DdzCombo lastRocket = {DDZ_COMBO_ROCKET, 0, 2};
        ok(ddz_hint(rocketHand, 3, &lastRocket, out, 8) == 0,
           "nothing can beat rocket (hint returns 0)");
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
