#ifndef DDZ_RULES_H
#define DDZ_RULES_H
/* ============================================================================
 *  斗地主规则层 —— 纯函数，无 IO、无全局状态、无 STL。
 *
 *  服务端与 GUI 客户端编译同一份 combo.cpp，保证"客户端预判"和"服务端裁定"
 *  永远一致。本层不得出现 send/recv/thread/文件操作。
 *
 *  规范来源：docs/03-规则说明.md
 * ========================================================================== */
#include "ddz_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 一手牌的形状。比较时看 type / main / len 三个字段。 */
typedef struct {
    int type;   /* DDZ_COMBO_xxx */
    int main;   /* 比较键：主牌点数（顺子/连对/飞机取最小点数），王炸为 0 */
    int len;    /* 张数 */
} DdzCombo;

/* 手牌排序：按点数升序，同点数按 suit。协议里所有牌列表都是这个顺序。 */
void ddz_sort_cards(int* cards, int n);

/* 识别牌型。合法返回 1 并填 *out；不合法返回 0（*out 不变）。
   cards 顺序任意；出现重复 id 视为不合法。不修改入参。 */
int ddz_identify_combo(const int* cards, int n, DdzCombo* out);

/* mine 能否压过 last。last 为 NULL 或 type==DDZ_COMBO_NONE 表示首出。 */
int ddz_can_beat(const DdzCombo* mine, const DdzCombo* last);

/* 一站式出牌校验（服务端与客户端都用它）。
   hand/hand_n：出牌者当前手牌；传 NULL 跳过"牌是否在手"检查。
   last：需要压过的牌型；NULL 表示首出。
   返回 0 = 合法；否则返回协议错误码：
     DDZ_ERR_CARD_NOT_OWNED / DDZ_ERR_BAD_COMBO / DDZ_ERR_CANNOT_BEAT */
int ddz_validate_play(const int* hand, int hand_n,
                      const int* cards, int n,
                      const DdzCombo* last);

/* 提示：从 hand 中找一手能压过 last 的牌，写入 out（容量 cap）。
   优先同牌型最小压制，其次炸弹，最后王炸。
   支持单张/对子/三张/三带一/三带二/顺子/连对/飞机（纯、带单、带对）/四带二。
   返回张数；0 表示没有能压的牌（应该 PASS）。last 为 NULL 表示"我首出"，
   此时返回手里最小的一张。 */
int ddz_hint(const int* hand, int hand_n, const DdzCombo* last,
             int* out, int cap);

/* 从 hand 中剔除 cards（调用方已保证 cards 都在 hand 里）。
   返回剩余张数。 */
int ddz_remove_cards(int* hand, int hand_n, const int* cards, int n);

/* 一副牌：deck[0..53] = 0..53 */
void ddz_make_deck(int* deck);

/* xorshift32 洗牌。seed 为 0 时用固定非零常量，保证可复现。 */
void ddz_shuffle(int* deck, int n, unsigned seed);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_RULES_H */
