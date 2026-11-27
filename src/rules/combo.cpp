/* ============================================================================
 *  combo.cpp —— 牌型识别、比较、校验、提示
 *
 *  纯函数层：不包含 socket / 线程 / 日志。服务端和 GUI 客户端编译同一份。
 *  规范：docs/03-规则说明.md
 * ========================================================================== */
#include "ddz_rules.h"

#include <cstdlib>
#include <cstring>

/* --------------------------------------------------------------- 小工具 */

static int rank_of(int id)
{
    return (id < DDZ_CARD_JOKER_SMALL) ? (id % 13) : (id - 52 + 13);
}

static int suit_of(int id)
{
    return (id < DDZ_CARD_JOKER_SMALL) ? (id / 13) : 4;
}

/* 按 (点数, 花色, id) 升序 —— 也就是玩家看到的排列顺序 */
static int card_cmp(const void* pa, const void* pb)
{
    int a = *(const int*)pa;
    int b = *(const int*)pb;
    int ra = rank_of(a), rb = rank_of(b);
    if (ra != rb) return ra - rb;
    int sa = suit_of(a), sb = suit_of(b);
    if (sa != sb) return sa - sb;
    return a - b;
}

void ddz_sort_cards(int* cards, int n)
{
    if (!cards || n < 2) return;
    qsort(cards, (size_t)n, sizeof(int), card_cmp);
}

/* ----------------------------------------------------------- 牌型识别 */

int ddz_identify_combo(const int* cards, int n, DdzCombo* out)
{
    int ranks[DDZ_MAX_HAND];
    int cnt[15];
    int distinct = 0;
    int i, r;

    if (!cards || !out) return 0;
    if (n < 1 || n > DDZ_MAX_HAND) return 0;

    std::memset(cnt, 0, sizeof(cnt));

    /* 合法性 + 去重检查（重复 id 视为非法：一副牌里不可能有两张一样的） */
    for (i = 0; i < n; ++i) {
        int id = cards[i];
        int j;
        if (id < 0 || id >= DDZ_NUM_CARDS) return 0;
        for (j = 0; j < i; ++j) {
            if (cards[j] == id) return 0;
        }
        ranks[i] = rank_of(id);
    }

    /* 点数升序（插入排序，n<=20） */
    for (i = 1; i < n; ++i) {
        int v = ranks[i];
        int j = i - 1;
        while (j >= 0 && ranks[j] > v) {
            ranks[j + 1] = ranks[j];
            --j;
        }
        ranks[j + 1] = v;
    }
    for (i = 0; i < n; ++i) ++cnt[ranks[i]];
    for (r = 0; r < 15; ++r) if (cnt[r]) ++distinct;

    /* 王炸 */
    if (n == 2 && cnt[13] == 1 && cnt[14] == 1) {
        out->type = DDZ_COMBO_ROCKET;
        out->main = 0;
        out->len  = 2;
        return 1;
    }

    /* 全部同点数 */
    if (distinct == 1) {
        int t = DDZ_COMBO_NONE;
        int m = ranks[0];
        if (n == 1) t = DDZ_COMBO_SINGLE;
        else if (n == 2) t = DDZ_COMBO_PAIR;
        else if (n == 3) t = DDZ_COMBO_TRIPLE;
        else if (n == 4) t = DDZ_COMBO_BOMB;
        else return 0;
        out->type = t;
        out->main = m;
        out->len  = n;
        return 1;
    }

    /* 三带一：3 + 1 */
    if (n == 4 && distinct == 2) {
        int r3 = -1, has1 = 0;
        for (r = 0; r < 15; ++r) {
            if (cnt[r] == 3) r3 = r;
            else if (cnt[r] == 1) has1 = 1;
        }
        if (r3 >= 0 && has1) {
            out->type = DDZ_COMBO_TRIPLE_ONE;
            out->main = r3;
            out->len  = 4;
            return 1;
        }
        return 0;
    }

    /* 三带二：3 + 2（带的一对必须同点数） */
    if (n == 5 && distinct == 2) {
        int r3 = -1, has2 = 0;
        for (r = 0; r < 15; ++r) {
            if (cnt[r] == 3) r3 = r;
            else if (cnt[r] == 2) has2 = 1;
        }
        if (r3 >= 0 && has2) {
            out->type = DDZ_COMBO_TRIPLE_TWO;
            out->main = r3;
            out->len  = 5;
            return 1;
        }
        return 0;
    }

    /* 四带二：4 张同点数 + 2 张任意单牌（共 6 张）。
       两张带牌可以同点数（按两张单牌算），也可以含 2/王。
       本版不支持四带两对（8 张），那种牌在下面任何分支都不会命中。 */
    if (n == 6) {
        int r4 = -1;
        for (r = 0; r < 15; ++r) {
            if (cnt[r] == 4) { r4 = r; break; }
        }
        if (r4 >= 0) {
            out->type = DDZ_COMBO_FOUR_TWO;
            out->main = r4;
            out->len  = 6;
            return 1;
        }
    }

    /* 顺子：5..12 张、点数连续、不含 2 与王（即最大点数 <= A） */
    if (n >= 5 && n <= 12 && distinct == n) {
        int ok = 1;
        for (i = 0; i + 1 < n; ++i) {
            if (ranks[i + 1] != ranks[i] + 1) {
                ok = 0;
                break;
            }
        }
        if (ok && ranks[n - 1] <= 11) {
            out->type = DDZ_COMBO_STRAIGHT;
            out->main = ranks[0];
            out->len  = n;
            return 1;
        }
    }

    /* 连对（双顺）：3 对起、点数连续、不含 2 与王 */
    if (n >= 6 && (n % 2) == 0) {
        int pairs = n / 2;
        int start;
        if (pairs >= 3) {
            for (start = 0; start + pairs - 1 <= 11; ++start) {
                int ok = 1;
                for (i = 0; i < pairs; ++i) {
                    if (cnt[start + i] != 2) { ok = 0; break; }
                }
                if (ok) {
                    out->type = DDZ_COMBO_PAIR_STRAIGHT;
                    out->main = start;
                    out->len  = n;
                    return 1;
                }
            }
        }
    }

    /* 飞机（纯三顺）：2 组起、点数连续、不含 2 与王 */
    if (n >= 6 && (n % 3) == 0) {
        int k = n / 3;
        int start;
        if (k >= 2 && k <= 6) {
            for (start = 0; start + k - 1 <= 11; ++start) {
                int ok = 1;
                for (i = 0; i < k; ++i) {
                    if (cnt[start + i] != 3) { ok = 0; break; }
                }
                if (ok) {
                    out->type = DDZ_COMBO_AIRPLANE;
                    out->main = start;
                    out->len  = n;
                    return 1;
                }
            }
        }
    }

    /* 飞机带对：k 组连续三张 + k 个不同点数的对子（翅膀不能是 4 张同点） */
    if (n >= 10 && (n % 5) == 0) {
        int k = n / 5;
        int start;
        if (k >= 2 && k <= 4) {
            for (start = 0; start + k - 1 <= 11; ++start) {
                int ok = 1, wings = 0;
                for (i = 0; i < k; ++i) {
                    if (cnt[start + i] != 3) { ok = 0; break; }
                }
                if (!ok) continue;
                for (r = 0; r < 15; ++r) {
                    if (r >= start && r < start + k) continue;   /* 机身躯干 */
                    if (cnt[r] == 0) continue;
                    if (cnt[r] != 2) { ok = 0; break; }
                    ++wings;
                }
                if (ok && wings == k) {
                    out->type = DDZ_COMBO_AIRPLANE_TWO;
                    out->main = start;
                    out->len  = n;
                    return 1;
                }
            }
        }
    }

    /* 飞机带单：k 组连续三张 + k 张任意单牌（可含 2/王，允许对子拆成两张单牌） */
    if (n >= 8 && (n % 4) == 0) {
        int k = n / 4;
        int start;
        if (k >= 2 && k <= 5) {
            for (start = 0; start + k - 1 <= 11; ++start) {
                int ok = 1;
                for (i = 0; i < k; ++i) {
                    if (cnt[start + i] != 3) { ok = 0; break; }
                }
                if (ok) {
                    out->type = DDZ_COMBO_AIRPLANE_ONE;
                    out->main = start;
                    out->len  = n;
                    return 1;
                }
            }
        }
    }

    return 0;
}

/* ------------------------------------------------------------- 比较 */

int ddz_can_beat(const DdzCombo* mine, const DdzCombo* last)
{
    if (!mine) return 0;
    if (!last || last->type == DDZ_COMBO_NONE) return 1;   /* 首出 */
    if (mine->type == DDZ_COMBO_ROCKET) return 1;          /* 王炸最大 */
    if (last->type == DDZ_COMBO_ROCKET) return 0;
    if (mine->type == DDZ_COMBO_BOMB && last->type != DDZ_COMBO_BOMB) return 1;
    if (mine->type != last->type) return 0;
    if (mine->len != last->len) return 0;
    return mine->main > last->main;
}

/* ------------------------------------------------------------- 校验 */

int ddz_validate_play(const int* hand, int hand_n,
                      const int* cards, int n,
                      const DdzCombo* last)
{
    DdzCombo c;
    int i, j;

    if (!cards || n < 1 || n > DDZ_MAX_HAND) return DDZ_ERR_BAD_COMBO;

    /* 1) 牌是否真的在手上（先查这个，错误码更贴近玩家直觉） */
    if (hand) {
        for (i = 0; i < n; ++i) {
            int in_cards = 0, in_hand = 0;
            for (j = 0; j < n; ++j) if (cards[j] == cards[i]) ++in_cards;
            for (j = 0; j < hand_n; ++j) if (hand[j] == cards[i]) ++in_hand;
            if (in_cards > in_hand) return DDZ_ERR_CARD_NOT_OWNED;
        }
    }

    /* 2) 牌型是否合法 */
    if (!ddz_identify_combo(cards, n, &c)) return DDZ_ERR_BAD_COMBO;

    /* 3) 能否压过上家 */
    if (last && last->type != DDZ_COMBO_NONE && !ddz_can_beat(&c, last)) {
        return DDZ_ERR_CANNOT_BEAT;
    }
    return DDZ_OK;
}

int ddz_remove_cards(int* hand, int hand_n, const int* cards, int n)
{
    int i, j;
    for (i = 0; i < n; ++i) {
        for (j = 0; j < hand_n; ++j) {
            if (hand[j] == cards[i]) {
                int k;
                for (k = j; k < hand_n - 1; ++k) hand[k] = hand[k + 1];
                --hand_n;
                break;
            }
        }
    }
    return hand_n;
}

/* ------------------------------------------------------------- 提示 */

/* 按点数索引手牌，方便"取 N 张同点数的牌" */
static void index_hand(const int* hand, int n, int byrank[15][4], int cnt[15])
{
    int i;
    std::memset(cnt, 0, sizeof(int) * 15);
    for (i = 0; i < n; ++i) {
        int r = rank_of(hand[i]);
        if (cnt[r] < 4) byrank[r][cnt[r]] = hand[i];
        ++cnt[r];
    }
}

static int take_rank(int byrank[15][4], int r, int k, int* out, int cap)
{
    int i;
    if (k > cap) return 0;
    for (i = 0; i < k; ++i) out[i] = byrank[r][i];
    return k;
}

static int take_rank_n(int byrank[15][4], int r, int k, int* out, int cap, int* m)
{
    int i;
    if (*m + k > cap) return 0;
    for (i = 0; i < k; ++i) out[(*m)++] = byrank[r][i];
    return k;
}

/* 构造出来的候选必须真的能被识别、且能压过 last。
   hint 的搜索是"贪心"的，遇到歧义牌型（例如翅膀恰好接成更长的飞机）时
   这一步会把不合法的候选挡掉，而不是把错误答案交给 UI。 */
static int hint_candidate_ok(const int* cards, int n, const DdzCombo* last)
{
    DdzCombo c;
    if (!ddz_identify_combo(cards, n, &c)) return 0;
    return ddz_can_beat(&c, last);
}

int ddz_hint(const int* hand, int hand_n, const DdzCombo* last,
             int* out, int cap)
{
    int byrank[15][4], cnt[15];
    int i, r, q;

    if (!hand || hand_n <= 0 || !out || cap <= 0) return 0;
    index_hand(hand, hand_n, byrank, cnt);

    /* 首出：出最小的单张 */
    if (!last || last->type == DDZ_COMBO_NONE) {
        for (r = 0; r < 15; ++r) {
            if (cnt[r] > 0) return take_rank(byrank, r, 1, out, cap);
        }
        return 0;
    }

    switch (last->type) {
    case DDZ_COMBO_SINGLE:
    case DDZ_COMBO_PAIR:
    case DDZ_COMBO_TRIPLE: {
        int need = (last->type == DDZ_COMBO_SINGLE) ? 1
                 : (last->type == DDZ_COMBO_PAIR)   ? 2 : 3;
        for (r = last->main + 1; r < 15; ++r) {
            if (cnt[r] >= need) return take_rank(byrank, r, need, out, cap);
        }
        break;
    }

    case DDZ_COMBO_TRIPLE_ONE: {
        for (r = last->main + 1; r < 15; ++r) {
            if (cnt[r] < 3) continue;
            for (q = 0; q < 15; ++q) {
                if (q == r || cnt[q] < 1) continue;
                {
                    int m = 0;
                    if (!take_rank_n(byrank, r, 3, out, cap, &m)) return 0;
                    if (!take_rank_n(byrank, q, 1, out, cap, &m)) return 0;
                    return m;
                }
            }
        }
        break;
    }

    case DDZ_COMBO_TRIPLE_TWO: {
        for (r = last->main + 1; r < 15; ++r) {
            if (cnt[r] < 3) continue;
            for (q = 0; q < 15; ++q) {
                if (q == r || cnt[q] < 2) continue;
                {
                    int m = 0;
                    if (!take_rank_n(byrank, r, 3, out, cap, &m)) return 0;
                    if (!take_rank_n(byrank, q, 2, out, cap, &m)) return 0;
                    return m;
                }
            }
        }
        break;
    }

    case DDZ_COMBO_STRAIGHT: {
        int len = last->len;
        int start;
        if (len < 5 || len > 12) break;
        for (start = last->main + 1; start + len - 1 <= 11; ++start) {
            int ok = 1, m = 0;
            for (i = 0; i < len; ++i) {
                if (cnt[start + i] < 1) { ok = 0; break; }
            }
            if (!ok) continue;
            for (i = 0; i < len; ++i) {
                if (m + 1 > cap) { ok = 0; break; }
                out[m++] = byrank[start + i][0];
            }
            if (ok) return m;
        }
        break;
    }

    case DDZ_COMBO_PAIR_STRAIGHT: {
        int pairs = last->len / 2;
        int start;
        if ((last->len % 2) != 0 || pairs < 3) break;
        if (cap < pairs * 2) break;
        for (start = last->main + 1; start + pairs - 1 <= 11; ++start) {
            int ok = 1, m = 0;
            for (i = 0; i < pairs; ++i) {
                if (cnt[start + i] < 2) { ok = 0; break; }
            }
            if (!ok) continue;
            for (i = 0; i < pairs; ++i) {
                take_rank_n(byrank, start + i, 2, out, cap, &m);
            }
            if (hint_candidate_ok(out, m, last)) return m;
        }
        break;
    }

    case DDZ_COMBO_AIRPLANE: {
        int k = last->len / 3;
        int start;
        if ((last->len % 3) != 0 || k < 2) break;
        if (cap < k * 3) break;
        for (start = last->main + 1; start + k - 1 <= 11; ++start) {
            int ok = 1, m = 0;
            for (i = 0; i < k; ++i) {
                if (cnt[start + i] < 3) { ok = 0; break; }
            }
            if (!ok) continue;
            for (i = 0; i < k; ++i) {
                take_rank_n(byrank, start + i, 3, out, cap, &m);
            }
            if (hint_candidate_ok(out, m, last)) return m;
        }
        break;
    }

    case DDZ_COMBO_AIRPLANE_ONE: {
        int k = last->len / 4;
        int start;
        if ((last->len % 4) != 0 || k < 2) break;
        if (cap < k * 4) break;
        for (start = last->main + 1; start + k - 1 <= 11; ++start) {
            int ok = 1, m = 0, need = k, q;
            for (i = 0; i < k; ++i) {
                if (cnt[start + i] < 3) { ok = 0; break; }
            }
            if (!ok) continue;
            for (i = 0; i < k; ++i) {
                take_rank_n(byrank, start + i, 3, out, cap, &m);
            }
            /* 翅膀取"机身之外"最小的牌；对子可以拆成两张单牌 */
            for (q = 0; q < 15 && need > 0; ++q) {
                int take;
                if (q >= start && q < start + k) continue;
                if (cnt[q] <= 0) continue;
                take = (cnt[q] < need) ? cnt[q] : need;
                for (i = 0; i < take; ++i) out[m++] = byrank[q][i];
                need -= take;
            }
            if (need > 0) continue;
            if (hint_candidate_ok(out, m, last)) return m;
        }
        break;
    }

    case DDZ_COMBO_AIRPLANE_TWO: {
        int k = last->len / 5;
        int start;
        if ((last->len % 5) != 0 || k < 2) break;
        if (cap < k * 5) break;
        for (start = last->main + 1; start + k - 1 <= 11; ++start) {
            int ok = 1, m = 0, chosen = 0, q;
            for (i = 0; i < k; ++i) {
                if (cnt[start + i] < 3) { ok = 0; break; }
            }
            if (!ok) continue;
            for (i = 0; i < k; ++i) {
                take_rank_n(byrank, start + i, 3, out, cap, &m);
            }
            /* 翅膀取机身之外最小的 k 个对子 */
            for (q = 0; q < 15 && chosen < k; ++q) {
                if (q >= start && q < start + k) continue;
                if (cnt[q] < 2) continue;
                take_rank_n(byrank, q, 2, out, cap, &m);
                ++chosen;
            }
            if (chosen < k) continue;
            if (hint_candidate_ok(out, m, last)) return m;
        }
        break;
    }

    case DDZ_COMBO_FOUR_TWO: {
        if (cap < 6) break;
        for (r = last->main + 1; r < 15; ++r) {
            int m = 0, need = 2;
            if (cnt[r] != 4) continue;
            for (i = 0; i < 4; ++i) out[m++] = byrank[r][i];
            /* 带牌取四张之外最小的两张；一对可以拆成两张单牌 */
            for (q = 0; q < 15 && need > 0; ++q) {
                int take;
                if (q == r || cnt[q] <= 0) continue;
                take = (cnt[q] < need) ? cnt[q] : need;
                for (i = 0; i < take; ++i) out[m++] = byrank[q][i];
                need -= take;
            }
            if (need > 0) continue;
            if (hint_candidate_ok(out, m, last)) return m;
        }
        break;
    }

    case DDZ_COMBO_BOMB: {
        for (r = last->main + 1; r < 15; ++r) {
            if (cnt[r] == 4) return take_rank(byrank, r, 4, out, cap);
        }
        break;
    }

    default:
        break;   /* 王炸压不了 */
    }

    /* 兜底：炸弹（王炸本身压不了王炸） */
    if (last->type != DDZ_COMBO_BOMB && last->type != DDZ_COMBO_ROCKET) {
        for (r = 0; r < 15; ++r) {
            if (cnt[r] == 4) return take_rank(byrank, r, 4, out, cap);
        }
    }
    /* 兜底：王炸 */
    if (last->type != DDZ_COMBO_ROCKET && cnt[13] >= 1 && cnt[14] >= 1) {
        if (cap < 2) return 0;
        out[0] = byrank[13][0];
        out[1] = byrank[14][0];
        return 2;
    }
    return 0;
}
