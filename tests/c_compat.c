/* ============================================================================
 *  c_compat.c —— 用 C99 编译器编译，只为了证明"对外头文件里没有 C++ 的东西"
 *
 *  这是 docs/interface_conventions.md 铁律 1（对外头文件不出现 STL / class）的自动检查：
 *  哪个头文件混进了 <vector> 或 class，这个文件就编不过。
 * ========================================================================== */
#include "ddz_protocol.h"
#include "ddz_rules.h"
#include "ddz_bot.h"
#include "ddz_client.h"
#include "ddz_server.h"
#include "messages.h"

#include <stddef.h>
#include <stdint.h>

int ddz_c_compat_probe(void)
{
    DdzCombo c;
    DdzEvent e;
    DdzBotView v;
    DdzServerConfig cfg;
    DdzLanRoom r;
    DdzResPolicy pol = DDZ_RES_POLICY_REQUIRED;
    DdzResScope sc = DDZ_RES_SCOPE_THEME;
    DdzResAckStatus ack = DDZ_RES_ACK_OK;
    DdzResStage stg = DDZ_RES_STAGE_DOWNLOADING;
    DdzResProgress prog;
    DdzMessageEntry me;
    DdzMessageCatalog cat;
    const DdzPresetMessage* pm;
    DdzClient* cli = NULL;
    char buf[128];
    char key_buf[DDZ_RES_KEY_LEN];
    char path_buf[DDZ_RES_PATH_MAX];
    const char* txt = NULL;
    uint64_t cache_bytes = 0;
    int cache_files = 0;
    int msg_id = 0;
    int acc = 0;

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
    cfg.res_policy = (int)pol;
    cfg.res_dir[0] = '\0';
    cfg.res_dir_count = 0;
    cfg.res_dirs[0][0] = '\0';

    r.port = DDZ_DEFAULT_PORT;
    r.occupied = 0;
    r.res_policy = DDZ_RES_POLICY_OPTIONAL;

    prog.stage = (int)stg;
    prog.policy = (int)DDZ_RES_POLICY_NONE;
    prog.total_items = 1;
    prog.done_items = 0;
    prog.failed_items = 0;
    prog.total_bytes = 100u;
    prog.done_bytes = 50u;
    prog.cur_item_bytes = 100u;
    prog.cur_item_done = 50u;
    prog.retry_count = 0;
    prog.speed_bps = 1024u;
    prog.cur_key[0] = '\0';
    prog.warning_text[0] = '\0';

    me.id = 1;
    me.text[0] = '\0';

    ddz_msg_catalog_init_default(&cat);
    acc += ddz_msg_catalog_load_text(&cat, "1\tHi\n", 5);
    acc += ddz_msg_catalog_count(&cat);
    acc += ddz_msg_catalog_at(&cat, 0, &msg_id, &txt);
    acc += ddz_msg_catalog_is_valid_id(&cat, msg_id);
    acc += (ddz_msg_catalog_text(&cat, msg_id) != NULL) ? 1 : 0;

    /* Exercise protocol v2 client & cache C99 API declarations */
    if (cli != NULL) {
        acc += ddz_client_res_progress(cli, &prog);
        acc += ddz_client_res_policy(cli);
        acc += ddz_client_res_warning_count(cli);
        acc += ddz_client_res_warning_text(cli, 0, buf, (int)sizeof(buf));
        acc += ddz_client_res_path(cli, "audio.bgm", path_buf, (int)sizeof(path_buf));
        acc += ddz_client_res_count(cli);
        acc += ddz_client_res_key_at(cli, 0, key_buf, (int)sizeof(key_buf),
                                     path_buf, (int)sizeof(path_buf));
        acc += ddz_client_set_cache_dir(cli, "cache");
        acc += ddz_client_set_user_id(cli, "user_01");
        acc += ddz_client_seat_user_id(cli, 0, buf, (int)sizeof(buf));
        acc += ddz_client_msg_count(cli);
        acc += ddz_client_msg_at(cli, 0, &msg_id, buf, (int)sizeof(buf));
        acc += ddz_client_msg_text(cli, msg_id, buf, (int)sizeof(buf));
    }
    acc += ddz_res_default_cache_dir(path_buf, (int)sizeof(path_buf));
    acc += ddz_res_cache_stats(NULL, &cache_bytes, &cache_files);
    acc += ddz_res_cache_clear(NULL);

    return acc + c.type + e.type + e.scope + v.seat + cfg.port + cfg.res_policy +
           r.port + r.res_policy + (int)sc + (int)ack + prog.stage + me.id +
           (int)cache_bytes + cache_files + (txt ? 1 : 0) +
           (pm ? pm->id : 0) + ddz_messages_count() + ddz_messages_is_valid_id(1) +
           DDZ_PROTOCOL_VERSION + DDZ_RES_LINE_MAX + DDZ_RES_CHUNK_B64_LEN +
           DDZ_USER_ID_LEN + DDZ_RES_KEY_LEN + DDZ_RES_TYPE_LEN +
           DDZ_RES_SHA256_HEX_LEN + DDZ_RES_MAX_ITEMS + DDZ_RES_MAX_FILE_BYTES +
           DDZ_RES_MAX_TOTAL_BYTES + DDZ_RES_MAX_RETRIES + DDZ_RES_STALL_TIMEOUT_MS +
           DDZ_RES_PATH_MAX + DDZ_RES_MAX_PACKS + DDZ_RES_SCOPE_DYNAMIC + DDZ_RES_ACK_PARTIAL +
           DDZ_RES_ACK_SKIP + DDZ_RES_STAGE_IDLE + DDZ_RES_STAGE_CONNECTING +
           DDZ_RES_STAGE_MANIFEST + DDZ_RES_STAGE_VERIFYING + DDZ_RES_STAGE_DONE +
           DDZ_RES_STAGE_FAILED + DDZ_EV_RES_PROGRESS + DDZ_EV_RES_WARNING +
           DDZ_EV_RES_READY + DDZ_EV_PROFILE + DDZ_ERR_RES_REQUIRED +
           DDZ_ERR_RES_NOT_FOUND + DDZ_ERR_RES_INVALID + DDZ_ERR_RES_TOO_LARGE +
           DDZ_MSG_CATALOG_MAX + DDZ_MSG_TEXT_CAP +
           DDZ_BID_TIMEOUT_SEC + DDZ_PLAY_TIMEOUT_SEC + DDZ_EV_REMATCH_REQ +
           DDZ_EV_AVATAR + DDZ_AVATAR_SIZE + DDZ_AVATAR_NONE_MAGIC_LEN +
           DDZ_ERR_BAD_MSG_ID + DDZ_ERR_FORBIDDEN_SCOPE + DDZ_MSG_SCOPE_FARMERS;
}
