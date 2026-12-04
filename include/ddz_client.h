#ifndef DDZ_CLIENT_H
#define DDZ_CLIENT_H
/* ============================================================================
 *  ddz_client.h —— GUI 客户端唯一需要用的接口
 *
 *  设计前提：调用者是"只有面向过程 C 基础"的队友。因此：
 *    - 不出现任何 STL 类型
 *    - 不跨线程回调：事件一律由主线程 poll 取
 *    - 不要求调用者维护本地状态：手牌/张数/轮到谁/倍数都能直接查
 *
 *  用法（整个游戏循环只需要这一种形状）：
 *      for (;;) {
 *          int n = ddz_client_poll(c, ev, 8);
 *          for (i = 0; i < n; ++i) handle(ev[i]);
 *          draw(c);              // 只用 ddz_client_* 查询
 *          FlushBatchDraw();
 *          Sleep(10);
 *      }
 *
 *  规范：docs/01-协议规范.md
 * ========================================================================== */
#include "ddz_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct DdzClient DdzClient;

/* ------------------------------------------------------------- 事件类型 */

enum {
    DDZ_EV_NONE = 0,
    DDZ_EV_CONNECTED,     /* seat  = 我的座位 */
    DDZ_EV_SEAT,          /* seat  = 谁入座；text = 昵称 */
    DDZ_EV_SEAT_LEAVE,    /* seat  = 谁离开 */
    DDZ_EV_START,         /* value = 首个叫分座位 */
    DDZ_EV_HAND,          /* cards/ncards = 我的全量手牌（整份覆盖） */
    DDZ_EV_COUNT,         /* cards[0..2] = 三家张数 */
    DDZ_EV_BID_TURN,      /* seat = 谁叫分；value = 当前最高分 */
    DDZ_EV_BID_DONE,      /* seat；value = 叫的分（0=不叫） */
    DDZ_EV_LANDLORD,      /* seat = 地主；value = 底分；cards[0..2] = 底牌 */
    DDZ_EV_REDEAL,        /* 三家全不叫，自动重发 */
    DDZ_EV_TURN,          /* seat = 该谁；lead/last_* 见下 */
    DDZ_EV_PLAYED,        /* seat；value = 牌型；cards/ncards = 出的牌 */
    DDZ_EV_PASSED,        /* seat */
    DDZ_EV_MULT,          /* value = 新倍数 */
    DDZ_EV_OVER,          /* seat = 赢家座位；value = 胜利方 0农民 1地主 */
    DDZ_EV_ERROR,         /* value = 错误码 */
    DDZ_EV_DISCONNECTED,  /* 连接已断 */
    DDZ_EV_INFO,          /* 调试信息，可忽略 */
    DDZ_EV_REMATCH_REQ,   /* seat = 发起再来一局申请的座位；text = 发起申请的用户昵称 */
    DDZ_EV_AVATAR,        /* seat = 更新头像的座位；value = 1 自定义位图 / 0 魔数回落默认头像 */
    DDZ_EV_MSG            /* seat = 发送座位；value = 短消息 ID；scope = DDZ_MSG_SCOPE_xxx */
};

typedef struct {
    int  type;
    int  seat;                  /* 相关座位；无关为 -1 */
    int  value;                 /* 叫分 / 底分 / 倍数 / 牌型 / 胜利方 / 错误码 / 短消息 ID */
    int  lead;                  /* 仅 EV_TURN：1 = 首出 */
    int  last_seat;             /* 仅 EV_TURN */
    int  last_type;             /* 仅 EV_TURN */
    int  last_main;             /* 仅 EV_TURN */
    int  last_len;              /* 仅 EV_TURN */
    int  scope;                 /* 仅 EV_MSG：DDZ_MSG_SCOPE_GLOBAL / DDZ_MSG_SCOPE_FARMERS */
    int  cards[DDZ_MAX_HAND];   /* 手牌 / 底牌 / 出的牌 / 三家张数 */
    int  ncards;
    char text[DDZ_TEXT_LEN];    /* 昵称或调试文本 */
} DdzEvent;

/* --------------------------------------------------------------- 生命周期 */

#define DDZ_CONNECT_TIMEOUT_MS 5000

DdzClient*  ddz_client_new(void);
void        ddz_client_free(DdzClient* c);

/* 连接并发 JOIN。返回 0 只代表 TCP 连上了；
   入座结果通过 EV_CONNECTED / EV_ERROR 异步到达。 */
int         ddz_client_connect(DdzClient* c, const char* host, int port,
                               const char* nick);

/* 非阻塞异步连接并发 JOIN（timeout_ms <= 0 时使用 DDZ_CONNECT_TIMEOUT_MS）。
   返回 0 表示已启动后台连接线程；入座通过 EV_CONNECTED 到达，
   连接失败/超时通过 EV_DISCONNECTED 到达，可通过 ddz_client_close 取消。 */
int         ddz_client_connect_async(DdzClient* c, const char* host, int port,
                                     const char* nick, int timeout_ms);
int         ddz_client_connecting(DdzClient* c);

void        ddz_client_close(DdzClient* c);

/* --------------------------------------------------------------- 命令 */
/* 都只负责"发出去"；服务端拒绝会以 EV_ERROR 异步回来。 */
int ddz_client_ready(DdzClient* c);
int ddz_client_bid(DdzClient* c, int score);
int ddz_client_play(DdzClient* c, const int* cards, int n);
int ddz_client_pass(DdzClient* c);
int ddz_client_ping(DdzClient* c);
int ddz_client_sync(DdzClient* c);
int ddz_client_send_msg(DdzClient* c, int msg_id, int scope);

/* --------------------------------------------------------------- 取事件 */

/* 非阻塞。返回本次取到的事件数（>=0）；<0 表示连接已失效。 */
int ddz_client_poll(DdzClient* c, DdzEvent* out, int max_events);

const char* ddz_client_last_error(DdzClient* c);

/* --------------------------------------------------------------- 本地镜像 */

int ddz_client_my_seat(DdzClient* c);          /* -1 = 未入座 */
int ddz_client_phase(DdzClient* c);            /* DDZ_PHASE_xxx */
int ddz_client_turn(DdzClient* c);             /* -1 = 无 */
int ddz_client_landlord(DdzClient* c);         /* -1 = 未定 */
int ddz_client_mult(DdzClient* c);
int ddz_client_base(DdzClient* c);
int ddz_client_count(DdzClient* c, int seat);
int ddz_client_hand(DdzClient* c, int* out, int cap);
int ddz_client_connected(DdzClient* c);
int ddz_client_nick(DdzClient* c, int seat, char* out, int cap);

/* --------------------------------------------------------------- 头像 */
/* 设置本地头像（NULL 或空串表示回落到魔数 DDZ_DEFAULT_AVATAR 的 BASE64）。
   若已连接，会立即向服务端同步并广播给其他客户端。 */
int ddz_client_set_avatar_b64(DdzClient* c, const char* b64);
int ddz_client_set_avatar_bmp(DdzClient* c, const unsigned char* bmp, int bmp_len);
int ddz_client_seat_has_avatar(DdzClient* c, int seat);
int ddz_client_seat_avatar_b64(DdzClient* c, int seat, char* out, int cap);
int ddz_client_seat_avatar_bmp(DdzClient* c, int seat, unsigned char* out, int cap);

/* --------------------------------------------------------------- 局域网扫描 */

#define DDZ_LAN_SCAN_MAX_ROOMS   16
#define DDZ_LAN_SCAN_TIMEOUT_MS  10000

typedef struct {
    char ip[64];
    int  port;
    int  protocol_version;
    int  phase;
    int  occupied;
    int  max_seats;
    int  bots;
    char host_nick[DDZ_NICK_LEN];
    int  is_local;
} DdzLanRoom;

typedef struct DdzLanScanner DdzLanScanner;

DdzLanScanner* ddz_lan_scanner_new(void);
void           ddz_lan_scanner_free(DdzLanScanner* sc);
int            ddz_lan_scanner_start(DdzLanScanner* sc, int port, int timeout_ms);
void           ddz_lan_scanner_stop(DdzLanScanner* sc);
int            ddz_lan_scanner_running(DdzLanScanner* sc);
int            ddz_lan_scanner_elapsed_ms(DdzLanScanner* sc);
int            ddz_lan_scanner_results(DdzLanScanner* sc, DdzLanRoom* out, int cap);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_CLIENT_H */
