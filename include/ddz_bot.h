#ifndef DDZ_BOT_H
#define DDZ_BOT_H
/* ============================================================================
 *  ddz_bot.h —— AI 出牌接口
 *
 *  bot 与网络玩家唯一的区别是"谁来决定"，不是"谁来校验"：
 *  服务端拿到 bot 的返回值后，仍然走 game_play() 的同一条校验路径。
 * ========================================================================== */
#include "ddz_protocol.h"
#include "ddz_rules.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int      seat;                   /* 我在几号位 */
    int      hand[DDZ_MAX_HAND];     /* 我的手牌（已排序） */
    int      hand_n;
    int      landlord;               /* 地主座位，-1 表示还没定 */
    int      lead;                   /* 1 = 我首出 */
    DdzCombo last;                   /* 需要压的牌型（lead=0 时有效） */
} DdzBotView;

/* 出牌决策。返回张数，牌写入 out（容量 cap）；返回 0 表示 PASS。
   lead=1 时不会返回 0。 */
int ddz_bot_decide(const DdzBotView* view, int* out, int cap);

/* 叫分决策。返回 0..3。
   top_bid   ：当前最高叫分
   is_last   ：我是不是最后一个叫分的人（用来避免三家全不叫的死循环）
   返回值保证 > top_bid 或等于 0。 */
int ddz_bot_bid(const DdzBotView* view, int top_bid, int is_last);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_BOT_H */
