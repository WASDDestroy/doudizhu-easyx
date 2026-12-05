#ifndef DDZ_SERVER_H
#define DDZ_SERVER_H
/* ============================================================================
 *  ddz_server.h —— 服务端对外入口
 *
 *  单线程 select 事件循环，3 个座位，无锁。
 *  bot 席位在同一个循环里被"喂"到该它动时，走与真人完全相同的校验入口。
 * ========================================================================== */
#include "ddz_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int      port;            /* 监听端口，<=0 用默认 9527 */
    int      bot_seats;       /* 位掩码：bit0=座位0 是 bot，bit1=座位1，bit2=座位2 */
    int      first_bidder;    /* 首个叫分座位 0..2；-1 = 每局随机 */
    unsigned seed;            /* 洗牌种子；0 = 用时间。固定 seed 可复现对局 */
    int      verbose;         /* 1 = 打印每条收发 */
    int      bid_timeout_ms;  /* 叫分超时毫秒；0 = 默认 20000，<0 = 禁用 */
    int      play_timeout_ms; /* 出牌超时毫秒；0 = 默认 30000，<0 = 禁用 */
    int      res_policy;      /* 资源策略 DDZ_RES_POLICY_xxx，默认 0 (NONE) */
    char     res_dir[DDZ_RES_PATH_MAX]; /* 兼容字段：res_dir_count == 0 时的单主题资源目录 */
    int      res_dir_count;   /* 0..DDZ_RES_MAX_PACKS；>0 时按 res_dirs[0..res_dir_count-1] 高→低优先级叠加 */
    char     res_dirs[DDZ_RES_MAX_PACKS][DDZ_RES_PATH_MAX];
} DdzServerConfig;

typedef struct DdzServer DdzServer;

DdzServer*  ddz_server_new(const DdzServerConfig* cfg);

/* 阻塞跑事件循环，直到 ddz_server_stop()。返回 0 = 正常退出。 */
int         ddz_server_run(DdzServer* s);

/* 起后台线程跑事件循环，立即返回。 */
int         ddz_server_start_async(DdzServer* s);

void        ddz_server_stop(DdzServer* s);
void        ddz_server_free(DdzServer* s);

/* 在等待阶段将所有空余座位（未入座的人类位）补位为机器人并尝试开局 */
int         ddz_server_fill_bots(DdzServer* s);

const char* ddz_server_last_error(void);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_SERVER_H */
