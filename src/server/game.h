#ifndef DDZ_GAME_H
#define DDZ_GAME_H
/* ============================================================================
 *  game.h —— 牌局状态机（服务端内部，不对外）
 *
 *  职责边界：
 *    game 不知道 socket 的存在，也不知道座位上是人还是 bot。
 *    它只做两件事：校验动作是否合法；把"发生了什么"写成待发送的协议行。
 *
 *  所有动作函数返回 0 表示成功，非 0 为协议错误码（DDZ_ERR_*）。
 *  失败时保证**没有任何副作用**——这是"错误不改变状态"的实现保证。
 * ========================================================================== */
#include "ddz_protocol.h"
#include "ddz_rules.h"
#include "ddz_bot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------- 待发消息箱 */

#define DDZ_OUTBOX_MAX 128

typedef struct {
    int  target[DDZ_OUTBOX_MAX];   /* -1 = 广播，否则发给该座位 */
    char line[DDZ_OUTBOX_MAX][DDZ_LINE_MAX];
    int  n;
} DdzOutbox;

void outbox_reset(DdzOutbox* o);

/* target: -1 广播，0..2 只发给该座位 */
void outbox_add(DdzOutbox* o, int target, const char* fmt, ...);

/* ---------------------------------------------------------------- 牌局 */

typedef struct DdzGame DdzGame;

DdzGame* game_new(unsigned seed);
void     game_free(DdzGame* g);

/* 开一局：洗牌、发牌、广播 START/HAND/COUNT/BID_TURN */
void     game_start(DdzGame* g, DdzOutbox* out);

/* 首个叫分座位；-1 表示每局随机 */
void     game_set_first_bidder(DdzGame* g, int seat);

/* 有人掉线：中止本局回到 WAITING */
void     game_abort(DdzGame* g);

int      game_bid(DdzGame* g, int seat, int score, DdzOutbox* out);
int      game_play(DdzGame* g, int seat, const int* cards, int n, DdzOutbox* out);
int      game_pass(DdzGame* g, int seat, DdzOutbox* out);
int      game_timeout_pass(DdzGame* g, int seat, DdzOutbox* out);

/* 查询（room 用来判断"现在该不该让 bot 动"） */
int      game_phase(const DdzGame* g);
int      game_turn(const DdzGame* g);
int      game_is_lead(const DdzGame* g);
unsigned game_turn_seq(const DdzGame* g);
int      game_landlord(const DdzGame* g);
int      game_base(const DdzGame* g);
int      game_mult(const DdzGame* g);
int      game_top_bid(const DdzGame* g);
int      game_bids_made(const DdzGame* g);
int      game_first_bidder(const DdzGame* g);
int      game_win_side(const DdzGame* g);
int      game_win_seat(const DdzGame* g);
int      game_hand_count(const DdzGame* g, int seat);
int      game_hand(const DdzGame* g, int seat, int* out, int cap);

/* 生成协议行 */
void     game_hand_line(const DdzGame* g, int seat, char* buf, int cap);
void     game_state_line(const DdzGame* g, char* buf, int cap);

/* bot 视角快照 */
void     game_bot_view(const DdzGame* g, int seat, DdzBotView* view);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_GAME_H */
