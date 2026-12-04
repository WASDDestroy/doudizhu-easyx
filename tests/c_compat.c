/* ============================================================================
 *  c_compat.c —— 用 C99 编译器编译，只为了证明"对外头文件里没有 C++ 的东西"
 *
 *  这是 docs/02-接口约定.md 铁律 1（对外头文件不出现 STL / class）的自动检查：
 *  哪个头文件混进了 <vector> 或 class，这个文件就编不过。
 * ========================================================================== */
#include "ddz_protocol.h"
#include "ddz_rules.h"
#include "ddz_bot.h"
#include "ddz_client.h"
#include "ddz_server.h"
#include "messages.h"

int ddz_c_compat_probe(void)
{
    DdzCombo c;
    DdzEvent e;
    DdzBotView v;
    DdzServerConfig cfg;
    DdzLanRoom r;
    const DdzPresetMessage* pm;

    c.type = DDZ_COMBO_SINGLE;
    c.main = 0;
    c.len  = 1;

    e.type = DDZ_EV_MSG;
    e.seat = -1;
    e.ncards = 0;
    e.scope = DDZ_MSG_SCOPE_GLOBAL;

    pm = ddz_messages_at(0);

    v.seat = 0;
    v.hand_n = 0;

    cfg.port = DDZ_DEFAULT_PORT;
    cfg.bot_seats = 0;
    cfg.first_bidder = -1;
    cfg.seed = 0;
    cfg.verbose = 0;
    cfg.bid_timeout_ms = 0;
    cfg.play_timeout_ms = 0;

    r.port = DDZ_DEFAULT_PORT;
    r.occupied = 0;

    return c.type + e.type + e.scope + v.seat + cfg.port + r.port +
           (pm ? pm->id : 0) + ddz_messages_count() + ddz_messages_is_valid_id(1) +
           DDZ_BID_TIMEOUT_SEC + DDZ_PLAY_TIMEOUT_SEC + DDZ_EV_REMATCH_REQ +
           DDZ_EV_AVATAR + DDZ_AVATAR_SIZE + DDZ_AVATAR_NONE_MAGIC_LEN +
           DDZ_ERR_BAD_MSG_ID + DDZ_ERR_FORBIDDEN_SCOPE + DDZ_MSG_SCOPE_FARMERS;
}
