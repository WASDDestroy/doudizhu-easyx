# 斗地主服务端 · 接口约定

> 目标读者：**只有面向过程 C 基础**的队友。
> 判定标准：队友只需要读 `docs/01-协议规范.md` 的"牌和牌型编号"两节 + 本文，就能写出 GUI，**不需要理解 socket、线程、状态机**。

---

## 1. 四条铁律

这四条不是为了"优雅"，是为了让队友不可能写错。后续所有代码 review 都以这四条为准。

| # | 铁律 | 原因 |
|---|---|---|
| 1 | **对外头文件里不出现任何 STL 类型**（`std::string`/`vector`/`map`…） | 队友的 `.c` 文件也要能 `#include` |
| 2 | **不跨线程回调**。所有事件由主线程 `poll()` 主动取 | 队友在回调里调 EasyX 会随机崩，且极难定位 |
| 3 | **资源由调用方给**：出参一律 `(buf, cap)`，库内不 `malloc` 给调用方 `free` | 谁分配谁释放，避免"该不该 free"的困惑 |
| 4 | **错误用返回码**，`0` = 成功，负数 = 失败；文字用 `*_last_error()` 取 | 不用异常、不用全局 errno |

命名约定：`ddz_<模块>_<动作>`，全小写下划线；句柄都是不透明指针；返回值 `int`。

---

## 2. 头文件分工

| 头文件 | 谁用 | 内容 |
|---|---|---|
| `include/ddz_protocol.h` | 三方 | 牌 id 宏、牌型枚举、阶段枚举、错误码、缓冲区尺寸上限 |
| `include/ddz_rules.h` | 服务端 + GUI | 牌型判定 / 比较 / 提示（**纯函数，无 IO，无状态**） |
| `include/ddz_client.h` | **GUI 队友** | 连接、发命令、取事件、查本地镜像 |
| `include/ddz_server.h` | 服务端自身 | 启动/停止服务、配置 bot 席位 |
| `include/ddz_bot.h` | 服务端 + bot | 一个函数：给状态，返回出什么牌 |
| `include/messages.h` | 服务端 + 客户端 | 编译期默认短消息表与可实例化房间目录 `DdzMessageCatalog`（纯 C99） |

`ddz_protocol.h` 与 `ddz_rules.h` 是**服务端和客户端共用的同一份源码**——不要复制粘贴成两份，这是最重要的一条组织纪律。

---

## 3. `ddz_rules.h`：牌型层（队友也需要）

```c
#ifndef DDZ_RULES_H
#define DDZ_RULES_H

#include "ddz_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 牌型 */
typedef struct {
    int type;       /* DDZ_COMBO_xxx，见 ddz_protocol.h */
    int main;       /* 比较键：主牌点数（顺子/连对/飞机取最小点数），王炸为 0 */
    int len;        /* 张数 */
} DdzCombo;

/* 识别牌型。合法返回 1 并填 *out；不合法返回 0（*out 不变）。
   cards 顺序任意，函数内部自己排序，不修改入参。 */
int ddz_identify_combo(const int* cards, int n, DdzCombo* out);

/* mine 能否压过 last。
   last 传 NULL 表示"首出"，此时只需 mine 本身合法（由 ddz_identify_combo 保证）。 */
int ddz_can_beat(const DdzCombo* mine, const DdzCombo* last);

/* 一站式出牌校验，服务端和客户端的"预判"都用它，保证两边结论一致。
   返回 0 = 合法；否则返回协议错误码（2001/2002/2003/2004）。
   hand/hand_n 为出牌者当前手牌，用于 2002 校验；传 NULL 可跳过。 */
int ddz_validate_play(const int* hand, int hand_n,
                      const int* cards, int n,
                      const DdzCombo* last);

/* 提示：从 hand 里找一手能压过 last 的牌，写入 out（容量 cap）。
   返回张数；0 表示没有能压的牌（该 PASS）。last 传 NULL 表示"我首出"。 */
int ddz_hint(const int* hand, int hand_n, const DdzCombo* last,
             int* out, int cap);

/* 手牌排序（升序，按 id）。GUI 每次拿到 HAND 后调一次即可。 */
void ddz_sort_cards(int* cards, int n);

#ifdef __cplusplus
}
#endif
#endif
```

**为什么规则层也要给队友**：GUI 需要在点击"出牌"时立刻告诉自己"牌型不对"，而不是发出去等服务器拒绝（有延迟、还要处理错误弹窗）。而且"提示"按钮必须本地算。所以 `ddz_rules.h` 是**共享**的，不是服务端私有的。

> 约束：`ddz_rules.c(pp)` 里不允许出现 `send`/`recv`/`WSAStartup`/`std::thread`。它必须能被一个不联网的单测程序直接链接。

---

## 4. `ddz_client.h`：队友唯一要真正用的接口

### 4.1 事件结构

```c
#define DDZ_MAX_HAND    20
#define DDZ_NICK_LEN    32
#define DDZ_TEXT_LEN    64

typedef struct {
    int  type;        /* DDZ_EV_xxx */
    int  seat;        /* 相关座位 0..2；无关时为 -1 */
    int  value;       /* 叫分 / 底分 / 倍数 / 牌型 type，视事件而定 */
    int  lead;        /* 仅 EV_TURN：1=首出，0=需压 */
    int  last_seat;   /* 仅 EV_TURN */
    int  last_type;   /* 仅 EV_TURN */
    int  last_main;   /* 仅 EV_TURN */
    int  last_len;    /* 仅 EV_TURN */
    int  scope;       /* 仅 EV_MSG：DDZ_MSG_SCOPE_GLOBAL / DDZ_MSG_SCOPE_FARMERS */
    int  cards[DDZ_MAX_HAND]; /* 我的全量手牌 / 底牌 / 出的牌 / 三家张数 */
    int  ncards;
    char text[DDZ_TEXT_LEN];  /* 昵称或调试文本 */
} DdzEvent;
```

### 4.2 事件类型与字段含义

| `type` | 何时来 | `seat` | `value` | `cards/ncards` | 队友要做什么 |
|---|---|---|---|---|---|
| `DDZ_EV_CONNECTED` | 连上并入座 | 我的座位 | — | — | 记下"我坐哪" |
| `DDZ_EV_SEAT` | 有人入座 | 该座位 | — | — | `text` = 昵称，显示玩家名 |
| `DDZ_EV_SEAT_LEAVE` | 有人离开 | 该座位 | — | — | 清空该位显示 |
| `DDZ_EV_START` | 新一局 | — | 首个叫分座位 | — | **清空上一局 UI** |
| `DDZ_EV_HAND` | 手牌变化 | 我的座位 | — | 我的全量手牌 | **整份覆盖**，不要自己删牌 |
| `DDZ_EV_COUNT` | 张数变化 | — | — | `cards[0..2]` = 三家张数 | 重绘"剩几张" |
| `DDZ_EV_BID_TURN` | 轮到某人叫分 | 该座位 | 当前最高分 | — | `seat==我` → 弹叫分按钮 |
| `DDZ_EV_BID_DONE` | 某人叫完 | 该座位 | 叫的分（0=不叫） | — | 显示气泡 |
| `DDZ_EV_LANDLORD` | 定地主 | 地主 | 底分 | `cards[0..2]` = 底牌 | 显示地主标记 + 底牌 |
| `DDZ_EV_REDEAL` | 三家全不叫 | — | — | — | 提示"流局，重新发牌" |
| `DDZ_EV_TURN` | 轮到某人出牌 | 该座位 | — | — | 用 `lead/last_*` 决定提示语 |
| `DDZ_EV_PLAYED` | 有人出牌 | 该座位 | 牌型 `type` | 出的牌 | 把牌打出去（动画） |
| `DDZ_EV_PASSED` | 有人过牌 | 该座位 | — | — | 显示"不要" |
| `DDZ_EV_MULT` | 倍数变化 | — | 新倍数 | — | 更新倍数显示 |
| `DDZ_EV_OVER` | 一局结束 | 赢家座位 | 胜利方 0=农民 1=地主 | — | 结算画面 |
| `DDZ_EV_ERROR` | 我的操作被拒 | — | 错误码 | — | 用错误码查中文提示 |
| `DDZ_EV_DISCONNECTED` | 断线 | — | — | — | 提示重连/退出 |
| `DDZ_EV_INFO` | 调试信息 | — | — | — | **忽略即可**，不要依赖 |
| `DDZ_EV_REMATCH_REQ` | 本局结束后其他玩家发起再来一局申请 | 发起座位 | — | — | `text` = 昵称，显示对应用户“发起再来一局申请”提示 |
| `DDZ_EV_AVATAR` | 某座位头像已同步或更新 | 该座位 | `1`=自定义位图，`0`=默认头像 | — | 调用 `ddz_client_seat_avatar_*` 更新渲染缓存 |
| `DDZ_EV_MSG` | 收到有权限接收的预设短消息广播 | 发送座位 | 短消息 ID | — | `scope` = 可见范围，`text` = 本地映射短消息文本 |
| `DDZ_EV_RES_PROGRESS` | 入座前资源下载阶段进度/阶段更新 | — | 当前 `DdzResStage` | — | 调用 `ddz_client_res_progress()` 渲染下载进度 |
| `DDZ_EV_RES_WARNING` | 非阻断性资源下载/校验告警 | — | 当前告警总数 | — | `text` = 截断告警，完整文本查 `ddz_client_res_warning_text()` |
| `DDZ_EV_RES_READY` | 入座前资源阶段就绪 | — | 策略 `DdzResPolicy` | — | `scope` = `DdzResAckStatus`；按 `ddz_client_res_path()` 加载主题资源 |
| `DDZ_EV_PROFILE` | 某座位玩家档案（`user_id` / `nick`）同步或更新 | 该座位 | — | — | `text` = `user_id`（可查 `ddz_client_seat_user_id()`） |

> `DDZ_EV_ERROR` 是**异步**的：`ddz_client_play()` 返回 0 只代表"发出去成功"，服务端可能随后拒绝。所以每个操作后都必须在下一帧检查是否收到 `EV_ERROR`。

### 4.3 函数

```c
typedef struct DdzClient DdzClient;

/* 创建/销毁。new 不需要参数，失败返回 NULL。 */
DdzClient* ddz_client_new(void);
void       ddz_client_free(DdzClient* c);

/* 连接并发送 JOIN。
   返回 0 只是 TCP 连上；入座结果通过 EV_CONNECTED / EV_ERROR 异步到达。
   host 传 "127.0.0.1" 或局域网 IP。 */
int ddz_client_connect(DdzClient* c, const char* host, int port, const char* nick);

/* 非阻塞异步连接并发送 JOIN（默认超时 DDZ_CONNECT_TIMEOUT_MS = 5000 ms，timeout_ms <= 0 使用默认值）。
   DNS/TCP 握手与 JOIN 发送均在内部后台线程完成，不阻塞主线程 UI；
   可通过 ddz_client_close() 立即取消正在进行的连接。
   成功入座时通过 DDZ_EV_CONNECTED 通知；连接失败或超时通过 DDZ_EV_DISCONNECTED 通知，
   具体原因可通过 ddz_client_last_error() 获取。 */
#define DDZ_CONNECT_TIMEOUT_MS 5000
int ddz_client_connect_async(DdzClient* c, const char* host, int port,
                             const char* nick, int timeout_ms);
int ddz_client_connecting(DdzClient* c);

/* 主动断开（会关 socket 并停内部收包线程）。 */
void ddz_client_close(DdzClient* c);

/* 命令。都只负责"发出去"，结果看事件。返回 0 = 已发出，<0 = 本地失败（未连接）。 */
int ddz_client_ready(DdzClient* c);
int ddz_client_bid(DdzClient* c, int score);              /* 0..3 */
int ddz_client_play(DdzClient* c, const int* cards, int n);
int ddz_client_pass(DdzClient* c);
int ddz_client_ping(DdzClient* c);
int ddz_client_send_msg(DdzClient* c, int msg_id, int scope);

/* 取事件。非阻塞：没事件就返回 0。
   返回本次取到的事件数（>=0）；<0 表示连接已失效。
   建议每帧调用一次，max_events 给 8~16。 */
int ddz_client_poll(DdzClient* c, DdzEvent* out, int max_events);

/* 最近一次错误的中文/英文描述，永不为 NULL。 */
const char* ddz_client_last_error(DdzClient* c);

/* ---- 本地镜像：UI 直接查，不用自己解析事件 ---- */
int ddz_client_my_seat(DdzClient* c);          /* -1 = 未入座 */
int ddz_client_phase(DdzClient* c);            /* DDZ_PHASE_xxx */
int ddz_client_turn(DdzClient* c);             /* 当前该谁动，-1 = 无 */
int ddz_client_landlord(DdzClient* c);         /* -1 = 还没定 */
int ddz_client_mult(DdzClient* c);
int ddz_client_count(DdzClient* c, int seat);  /* 某座位剩几张 */
int ddz_client_hand(DdzClient* c, int* out, int cap); /* 返回我的手牌张数 */
int ddz_client_connected(DdzClient* c);        /* 1/0 */

/* ---- 头像配置与查询（经统一动态资源通道自动收发） ---- */
int ddz_client_set_avatar_b64(DdzClient* c, const char* b64); /* NULL/空串表示清空回落默认头像 */
int ddz_client_set_avatar_bmp(DdzClient* c, const unsigned char* bmp, int bmp_len);
int ddz_client_seat_has_avatar(DdzClient* c, int seat);       /* 1=有自定义位图，0=默认文本头像 */
int ddz_client_seat_avatar_b64(DdzClient* c, int seat, char* out, int cap);
int ddz_client_seat_avatar_bmp(DdzClient* c, int seat, unsigned char* out, int cap);

/* ---- 资源下载进度、缓存路径、玩家档案与房间短消息目录（v2） ---- */
typedef enum {
    DDZ_RES_STAGE_IDLE        = 0,
    DDZ_RES_STAGE_CONNECTING  = 1,
    DDZ_RES_STAGE_MANIFEST    = 2,
    DDZ_RES_STAGE_DOWNLOADING = 3,
    DDZ_RES_STAGE_VERIFYING   = 4,
    DDZ_RES_STAGE_DONE        = 5,
    DDZ_RES_STAGE_FAILED      = 6
} DdzResStage;

typedef struct {
    int      stage;
    int      policy;
    int      total_items;
    int      done_items;
    int      failed_items;
    uint64_t total_bytes;
    uint64_t done_bytes;
    uint64_t cur_item_bytes;
    uint64_t cur_item_done;
    int      retry_count;
    uint64_t speed_bps;
    char     cur_key[DDZ_RES_KEY_LEN];
    char     warning_text[128];
} DdzResProgress;

int ddz_client_res_progress(DdzClient* c, DdzResProgress* out);
int ddz_client_res_policy(DdzClient* c);
int ddz_client_res_warning_count(DdzClient* c);
int ddz_client_res_warning_text(DdzClient* c, int idx, char* out, int cap);
int ddz_client_res_path(DdzClient* c, const char* key, char* out, int cap);
int ddz_client_res_count(DdzClient* c);
int ddz_client_res_key_at(DdzClient* c, int idx,
                          char* key_out, int key_cap,
                          char* path_out, int path_cap);
int ddz_client_set_cache_dir(DdzClient* c, const char* dir);
int ddz_client_set_user_id(DdzClient* c, const char* uid);
int ddz_client_seat_user_id(DdzClient* c, int seat, char* out, int cap);
int ddz_client_msg_count(DdzClient* c);
int ddz_client_msg_at(DdzClient* c, int idx, int* id_out, char* text_out, int text_cap);
int ddz_client_msg_text(DdzClient* c, int msg_id, char* out, int cap);

/* ---- 全局内容寻址资源缓存工具 ---- */
int ddz_res_default_cache_dir(char* out, int cap);
int ddz_res_cache_stats(const char* dir, uint64_t* out_bytes, int* out_files);
int ddz_res_cache_clear(const char* dir);
```

### 4.4 局域网房间扫描（`DdzLanScanner`）

```c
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
    int  res_policy;
} DdzLanRoom;

typedef struct DdzLanScanner DdzLanScanner;

DdzLanScanner* ddz_lan_scanner_new(void);
void           ddz_lan_scanner_free(DdzLanScanner* sc);
int            ddz_lan_scanner_start(DdzLanScanner* sc, int port, int timeout_ms);
void           ddz_lan_scanner_stop(DdzLanScanner* sc);
int            ddz_lan_scanner_running(DdzLanScanner* sc);
int            ddz_lan_scanner_elapsed_ms(DdzLanScanner* sc);
int            ddz_lan_scanner_results(DdzLanScanner* sc, DdzLanRoom* out, int cap);
```

- 只扫描指定端口（GUI 传入 `DDZ_DEFAULT_PORT` = 9527），默认超时 `10000` ms。
- 后台线程通过 UDP 广播 + 同网段非阻塞 TCP `PROBE` 探测，主线程每帧通过 `ddz_lan_scanner_running` / `ddz_lan_scanner_results` 拉取状态与结果，不跨线程回调。

### 4.5 线程模型（队友不需要管，但要知道）

```
主线程                       库内部收包线程（1 个）
  │                              │
  │ ddz_client_play() ──send──→  │
  │                              │ ←recv 一行 → 解析 → 加锁塞进事件队列
  │ ddz_client_poll() ←─队列─────┘
  │ EasyX 绘图（只在这里）
```

- **所有对 `DdzClient` 的公开函数都只应在主线程调用**（内部有锁保护，但 UI 逻辑必须单线程）。
- 库里**绝不会**在收包线程里回调你的代码 —— 这是铁律 2 的实现。
- 因此：`EasyX` 的所有调用（`line`/`outtextxy`/`FlushBatchDraw`）只发生在主线程。

### 4.6 最小可运行骨架（可以直接抄给队友）

```c
#include <graphics.h>
#include <stdio.h>
#include "ddz_client.h"
#include "ddz_rules.h"

static DdzClient* g_cli;

static void on_event(const DdzEvent* e)
{
    switch (e->type) {
    case DDZ_EV_CONNECTED:   /* 我坐 e->seat */ break;
    case DDZ_EV_HAND:        /* 手牌整份覆盖，len = e->ncards */ break;
    case DDZ_EV_BID_TURN:    /* e->seat==我的座位 → 开叫分按钮 */ break;
    case DDZ_EV_TURN:        /* e->seat==我的座位 → 开"出牌/不要" */ break;
    case DDZ_EV_ERROR:       /* e->value = 错误码，弹一行提示 */ break;
    default: break;
    }
}

int main(void)
{
    DdzEvent ev[8];
    ExMessage m;

    g_cli = ddz_client_new();
    if (!ddz_client_connect(g_cli, "127.0.0.1", 9527, "alice")) {
        printf("connect failed: %s\n", ddz_client_last_error(g_cli));
        return 1;
    }

    initgraph(1024, 640);
    BeginBatchDraw();

    for (;;) {                      /* 主循环：取事件 → 画 → 收消息 */
        int n = ddz_client_poll(g_cli, ev, 8);
        int i;
        if (n < 0) break;           /* 断开 */
        for (i = 0; i < n; ++i) on_event(&ev[i]);

        draw_table(g_cli);          /* 内部只用 ddz_client_* 查询 */

        FlushBatchDraw();
        while (peekmessage(&m, EX_MOUSE | EX_KEY)) on_input(g_cli, &m);
        Sleep(10);
    }

    ddz_client_free(g_cli);
    closegraph();
    return 0;
}
```

**注意这个循环的形状**：取事件 → 画 → 收消息 → `Sleep(10)`。整个 GUI 只有这一个 `while`，没有第二处线程，也没有"改了数组要记得通知"的问题——因为画的时候永远直接查 `ddz_client_*`。

---

## 5. `ddz_server.h`：服务端自己用

```c
typedef struct {
    int      port;            /* 监听端口，0 → 默认 9527 */
    int      bot_seats;       /* 位掩码：bit0=座位0 是 bot，bit1=座位1，bit2=座位2 */
    int      first_bidder;    /* 首个叫分座位；-1 = 随机 */
    unsigned seed;            /* 洗牌种子；0 = 用时间。固定 seed 可复现对局 */
    int      verbose;         /* 1 = 打印每条收发（调试用） */
    int      bid_timeout_ms;  /* 叫分超时毫秒；0 = 默认 20000，<0 = 禁用 */
    int      play_timeout_ms; /* 出牌超时毫秒；0 = 默认 30000，<0 = 禁用 */
    int      res_policy;      /* 资源策略 DDZ_RES_POLICY_xxx，0 = NONE */
    char     res_dir[DDZ_RES_PATH_MAX]; /* 兼容字段：当 res_dir_count == 0 时作为单主题资源目录 */
    int      res_dir_count;   /* 0..DDZ_RES_MAX_PACKS (16)；>0 时按 res_dirs[0..res_dir_count-1] 高→低优先级叠加 */
    char     res_dirs[DDZ_RES_MAX_PACKS][DDZ_RES_PATH_MAX];
} DdzServerConfig;

DdzServer* ddz_server_new(const DdzServerConfig* cfg);
int        ddz_server_run(DdzServer* s);          /* 阻塞跑直到 stop（独立 exe 用） */
int        ddz_server_start_async(DdzServer* s);  /* 起线程后立刻返回 */
void       ddz_server_stop(DdzServer* s);
void       ddz_server_free(DdzServer* s);
const char* ddz_server_last_error(void);
```

- 服务端**单线程 `select`**，不玩线程池：3 个连接而已。
- bot 席位在 `select` 轮询里被"喂"到该它动时，直接调 `ddz_bot_decide()` 并以与网络玩家**完全相同的入口**提交出牌（铁律：bot 不能绕过校验）。
- `ddz_server_run` 内部只做：`select` → 收行 → 分发到 `game` → 广播。牌的逻辑全部在 `src/server/game.cpp`。

---

## 6. `ddz_bot.h`：AI 接口

```c
typedef struct {
    int  seat;                 /* 我在几号位 */
    int  hand[DDZ_MAX_HAND];   /* 我的手牌 */
    int  hand_n;
    int  landlord;             /* 地主座位 */
    int  lead;                 /* 1 = 我首出 */
    DdzCombo last;             /* 需要压的牌型（lead=0 时有效） */
} DdzBotView;

/* 返回要出的牌张数，牌写入 out（容量 cap）；返回 0 表示 PASS。
   lead=1 时不允许返回 0（必须出牌）。 */
int ddz_bot_decide(const DdzBotView* view, int* out, int cap);
```

bot 的策略实现约 80 行：能压就压最小的，首出就出最小的单张/对子。**它和真人唯一的区别是"谁来决定"，不是"谁来校验"。**

---

## 7. 调用约定速查

| 项 | 约定 |
|---|---|
| 成功 | 返回 `0`（或事件数 `>= 0`） |
| 失败 | 返回负数，`..._last_error()` 给描述 |
| 事件 | `poll` 拉取，主线程处理 |
| 缓冲区 | 调用方提供，容量由宏给出 |
| 分配 | 谁 `new` 谁 `free`；事件队列内部管理，用户不碰 |
| 编译 | 头文件 `extern "C"` 包裹，可被 `.c` 和 `.cpp` 同时包含 |
| 字符集 | 接口里**不出现中文字符串**；中文提示由 GUI 用错误码映射 |

**错误码 → 中文提示**（GUI 侧建议直接抄这张表）：

| code | 提示 |
|---|---|
| 1001 | 指令过长（连接已断开） |
| 1002 | 指令有误 |
| 1003 | 请先加入房间 |
| 1004 | 还没轮到你 |
| 1005 | 当前不能这么做 |
| 1010 | 房间已满 |
| 1012 | 你已经加入过了 |
| 1013 | 房间要求先下载必需资源（连接已断开） |
| 1014 | 请求的资源不存在 |
| 1015 | 资源参数或校验不合法 |
| 1016 | 资源体积超出上限 |
| 2001 | 牌型不合法 |
| 2002 | 你没有这些牌 |
| 2003 | 压不过上家 |
| 2004 | 你是首出，必须出牌 |
| 2005 | 叫分必须高于当前最高分 |
| 2006 | 预设短消息不存在 |
| 2007 | 当前身份不能发送仅农民可见消息 |
| 9001 | 服务器内部错误 |

---

## 8. 编译与链接：**队友不需要碰 CMake**

### 8.1 结论

**不引入 CMake，也不引入 make。** 只有 `build.bat` 里几行 g++。

实测（本机 MinGW g++ 14.3.0，`-O2`，全量重编译，不含增量）：

| 场景 | 耗时 |
|---|---|
| 服务端全量（11 个 C 风格 TU） | **≈ 1.2 s** |
| 客户端全量（含 2 个拉 `easyx.h` 的 TU） | **≈ 4.5 s** |
| 重 STL 头文件的对照组（`<map>`/`<sstream>`） | ≈ 8.3 s |

本项目全是 C 风格、头文件很轻，**增量构建省下的 0.5 秒，抵不上让队友先装好、学会 CMake 的成本**。CMake 真正的价值（依赖图、跨平台、大工程增量）在这里一条都用不上。
真到哪天文件多到全量重编要等十几秒，只改 `build.bat` 一个文件，队友无感——这也正是"构建入口收敛到一个 .bat"的好处。

### 8.2 `build.bat`

```bat
build.bat            :: 全部构建（server + tests + console + gui）
build.bat server     :: 只建服务端
build.bat test       :: 只跑测试
build.bat clean      :: 清掉 build\
```

内部就是几条 g++ / gcc 命令，链接差异完全由参数体现：

```bat
:: 服务端：控制台子系统，只链 winsock，绝不链 easyx
g++.exe -std=c++17 -O2 -Iinclude -Isrc -Isrc\net -Isrc\server -mconsole ^
        -o build\ddz_server.exe src\server\main.cpp src\server\room.cpp ^
        src\server\game.cpp src\net\tcp.cpp src\rules\combo.cpp ^
        src\rules\deck.cpp src\bot\simple_bot.cpp -lws2_32

:: 无 GUI 的测试客户端：故意用 gcc 按 C99 编译 .c，再用 g++ 链接
::   —— 这一步就是"接口对 C 友好"的活证明
gcc.exe -std=c99 -Iinclude -Isrc -Isrc\net -c demo\console_client\main.c -o build\console_main.o
g++.exe ... -o build\ddz_console.exe build\console_main.o src\client\client.cpp ...

:: GUI 客户端：窗口子系统 + EasyX(UNICODE) + winmm（内嵌 WAV 音效与循环 BGM）
::   resource.rc 先由 windres 编成 build\gui_res.o，再随目标文件一起链接
g++.exe -std=c++17 -O2 -DUNICODE -D_UNICODE -Iinclude -Isrc -Isrc\net -Isrc\server ^
        -Isrc\gui -Isrc\gui\widgets -mwindows -o build\ddz_client.exe ^
        src\gui\main.cpp src\gui\sound.cpp build\gui_res.o src\client\client.cpp ^
        src\net\tcp.cpp src\rules\combo.cpp src\rules\deck.cpp ^
        -leasyxw -lgdi32 -lole32 -lwinmm -lws2_32
```

源文件清单是 `build.bat` 里的**显式列表**（不是 glob）：漏了文件会立刻链接报错，比"悄悄没参与编译"好排查。

### 8.2.1 两个测试

| 测试 | 覆盖 |
|---|---|
| `build\test_combo.exe`（112 条） | 牌型识别、比较、校验、提示，即 `docs/03-规则说明.md` §9 全部用例 |
| `build\test_game.exe`（840 条） | 状态机：错误码顺序、**失败动作无副作用**、连续两家 PASS 后重新首出、流局重发、200 局全自动对局 |
| `tests/c_compat.c` | 用 `gcc -std=c99` 编译五个对外头文件，证明其中没有 C++/STL 成分 |


`.vscode/tasks.json` 已改成调用 `build.bat`，队友照旧 `Ctrl+Shift+B`。

### 8.3 给队友的交付物（四样）

1. `include/` 目录（5 个头文件）
2. `src/client/` `src/net/` `src/rules/` 的源码（**直接一起编，不给 `.a`**——静态库的链接顺序问题会吃掉半天）
3. `demo/console_client/main.c`——**纯 C 写的参考客户端**，能自动打完整局。队友卡住时对着它抄，比看文档快。
4. `docs/01-协议规范.md` + 本文

他的 `build.bat` 那一条命令改成自己的文件列表即可，不需要理解链接器。

> **三个构建期坑（都踩过了）**
> 1. `build.bat` 必须 **ASCII + CRLF**。中文注释或 LF 换行会让 `cmd.exe` 把注释当命令执行（实测报 `'什么不引入' is not recognized`）。
> 2. `winsock2.h` 必须在 `easyx.h`/`graphics.h` 之前 include，否则触发 `#warning Please include winsock2.h before windows.h`。共享头里已经处理，队友不用管。
> 3. 用 `g++` 编 `.c` 文件时会**当成 C++** 编，别指望它验证"C 兼容性"。真要验证就用 `gcc -std=c99 -c`（`build.bat test` 里就是这么做的）。

---

## 9. 给队友的三句话

1. 你的世界里**没有 socket**：`ddz_client_connect` 一次，之后 `while(1){ poll→画→Sleep(10) }`。
2. 你的世界里**没有"本地状态"**：手牌、张数、轮到谁、倍数，全部用 `ddz_client_*` 查。
3. 出牌前想先自己判断一下，就调 `ddz_validate_play`；提示按钮调 `ddz_hint`。**结论和服务端一定一致**，因为用的是同一份 `combo.cpp`。
