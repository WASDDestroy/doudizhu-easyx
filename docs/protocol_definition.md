# 斗地主服务端 · 协议规范 v1

> **本文件具有规范效力。** 服务端、GUI 客户端、AI bot 三方以此为准。
> 代码与本文不一致时以本文为准；要改协议，**先改本文再改代码**。
>
> 适用范围：`ddz_server.exe` ↔ 任意客户端，走 TCP，明文。

---

## 1. 传输层约定

| 项 | 约定 |
|---|---|
| 传输 | TCP，默认端口 **9527**（`ddz_server --port N` 可改）；同端口同时监听 UDP 用于局域网 `PROBE` 探测 |
| 编码 | 命令与参数为 **ASCII**；昵称字段为 **UTF-8**（不含空白字符） |
| 分帧 | **一行一条消息**，以 `\n` 结尾；行尾的 `\r` 由接收方丢弃，因此 `telnet`/`nc` 可直接手敲 |
| 行长上限 | **512 字节**（不含 `\n`）。超长 → 回 `ERR 1001 LINE_TOO_LONG` 并**关闭连接** |
| 大小写 | **命令关键字必须大写**；昵称保留原样 |
| 参数分隔 | 单个或多个空格均可；解析方按空白切分，忽略空 token |
| 空行 | 忽略（不算消息、不回错误） |
| 字符集边界 | 协议里**不出现中文**：`ERR`/`INFO` 的文本一律英文，GUI 自行用错误码映射中文提示 |

> 为什么协议不用中文：控制台代码页是 GBK，源码 UTF-8，混着走必然乱码。协议保持纯 ASCII，中文只存在于 GUI 像素里，是最省事的分界线。

---

## 2. 牌的表示

一副牌 54 张，用整数 `id ∈ [0, 53]` 唯一标识。

```
普通牌:  id = suit * 13 + rank       (suit ∈ [0,3], rank ∈ [0,11])
         0=♣ 1=♦ 2=♥ 3=♠  （具体花色映射不影响逻辑，客户端自定显示）

rank:    0=3  1=4  2=5  3=6  4=7  5=8  6=9  7=10  8=J  9=Q  10=K  11=A  12=2

王:      52 = 小王（黑王）      53 = 大王（红王）
```

因此：

| 牌 | id |
|---|---|
| 3♣ 3♦ 3♥ 3♠ | 0, 13, 26, 39 |
| 2♣ 2♦ 2♥ 2♠ | 12, 25, 38, 51 |
| 大王 | 53 |

**派生规则（服务端与客户端必须一致）**：

- `rank(id) = id % 13`（`id >= 52` 时另算：52→rank 13，53→rank 14）
- 点数大小：`3 < 4 < ... < K < A < 2 < 小王 < 大王`，即 `rank 0..11` 依次增大，之后是 13、14。
- 牌列表在协议中**一律按点数升序**（rank 小的在前，同 rank 按 suit，王在最后）出现。
  这样客户端拿到 `HAND` 直接就能画，不需要自己再排一次。

---

## 3. 牌型编码

`type` 出现在 `PLAYED` / `TURN` / `STATE` 中：

| type | 名称 | 张数 | 比较键 `main` |
|---|---|---|---|
| 0 | 无（首出时使用） | 0 | 0 |
| 1 | 单张 | 1 | rank |
| 2 | 对子 | 2 | rank |
| 3 | 三张 | 3 | rank |
| 4 | 三带一 | 4 | 三张的 rank |
| 5 | 三带二 | 5 | 三张的 rank |
| 6 | 顺子 | 5–12 | 最小 rank |
| 7 | 炸弹 | 4 | rank |
| 8 | 王炸 | 2 | 0（固定最大） |
| 9 | 连对 | 6–20 | 最小 rank |
| 10 | 飞机（纯三顺） | 6–18 | 三张序列最小 rank |
| 11 | 飞机带单 | 8–20 | 三张序列最小 rank |
| 12 | 飞机带对 | 10–20 | 三张序列最小 rank |
| 13 | 四带二 | 6 | 四张的 rank |

> type `0..8` 是 v1 原值，保持不变；`9..12` 为 v1.1 追加；`13` 为 v1.2 追加。
> 连对/飞机/四带二必须 `type` 与 `len` 都相同才可比；纯飞机、飞机带单、飞机带对是不同 `type`。
> `DDZ_PROTOCOL_VERSION` 仍为 **1**：本次只追加 `type` 枚举值，消息语法和字段都没变。

`len` = 张数。比较规则见 `03-规则说明.md`（本轮先由 §4.7 摘要给出）。

---

## 4. 消息一览

### 4.1 客户端 → 服务端（C2S）

| 命令 | 语法 | 说明 |
|---|---|---|
| `JOIN` | `JOIN <nick>` | 请求入座，分配到当前**最小空闲座位**。成功后服务端回 `HELLO` + 广播 `SEAT` |
| `READY` | `READY` | 声明已准备。三人全部 READY 后自动开局 |
| `BID` | `BID <0\|1\|2\|3>` | 叫分。`0` = 不叫 |
| `PLAY` | `PLAY <id> [<id> ...]` | 出牌，1–20 张，顺序任意（服务端自行排序） |
| `PASS` | `PASS` | 过牌 |
| `SYNC` | `SYNC` | 请求全量状态（断线恢复/UI 重建用） |
| `AVATAR_BEGIN` | `AVATAR_BEGIN <total_b64_len>` | 声明开始上传头像 BASE64 载荷（`1 <= total_b64_len <= 349616` 且为 4 的倍数） |
| `AVATAR_DATA` | `AVATAR_DATA <b64_chunk>` | 上传头像 BASE64 分片（单片长度 `<= 440`，保证整行 `<= 512` 字节） |
| `AVATAR_END` | `AVATAR_END` | 结束头像上传并提交校验，校验通过后服务端保存并向全体广播该座位头像 |
| `PROBE` | `PROBE` | 局域网/房间状态探测（可在 `JOIN` 前通过 TCP 或向服务端端口发送 UDP 报文），不占用玩家席位，服务端回 `ROOM` |
| `MSG` | `MSG <msg_id> <GLOBAL\|FARMERS>` | 对局中发送预设短消息；报文仅含指令、编译期预设短消息 ID 与可见对象（`GLOBAL` 全场可见，`FARMERS` 仅农民可见），不传正文文本 |
| `PING` | `PING` | 心跳，服务端立即回 `PONG` |
| `QUIT` | `QUIT` | 主动退出，服务端关闭连接 |

### 4.2 服务端 → 客户端（S2C）

| 命令 | 语法 | 发送时机 | 接收者 |
|---|---|---|---|
| `HELLO` | `HELLO <ver> <seat>` | `JOIN` 成功后 | 该客户端 |
| `ROOM` | `ROOM <ver> <port> <phase> <occupied> <max_seats> <bots> <host_nick>` | 回应 `PROBE` | 该客户端 / 探测来源 |
| `SEAT` | `SEAT <seat> <nick>` | 有人入座 | 全体 |
| `SEAT_LEAVE` | `SEAT_LEAVE <seat>` | 有人离开 | 全体 |
| `START` | `START <first_bidder>` | 一局开始 | 全体 |
| `HAND` | `HAND <id>...` | 发牌后 / 地主拿底牌后 / **本人出牌成功后** / `SYNC` 后 | **仅本人** |
| `COUNT` | `COUNT <n0> <n1> <n2>` | 任何改变手牌数的事件之后 | 全体 |
| `BID_TURN` | `BID_TURN <seat> <top>` | 轮到某人叫分 | 全体 |
| `BID_DONE` | `BID_DONE <seat> <score>` | 某人完成叫分（`0`=不叫） | 全体 |
| `LANDLORD` | `LANDLORD <seat> <c1> <c2> <c3> <base>` | 定地主，公开三张底牌 | 全体 |
| `REDEAL` | `REDEAL` | 三家全不叫，流局 | 全体 |
| `TURN` | `TURN <seat> <lead> <last_seat> <last_type> <last_main> <last_len>` | 轮到某人出牌 | 全体 |
| `PLAYED` | `PLAYED <seat> <type> <main> <len> <id>...` | 有人出牌 | 全体 |
| `PASSED` | `PASSED <seat>` | 有人过牌 | 全体 |
| `MULT` | `MULT <value>` | 倍数变化（炸弹/王炸） | 全体 |
| `OVER` | `OVER <side> <seat> <base> <mult> <s0> <s1> <s2>` | 一局结束 | 全体 |
| `REMATCH_REQ` | `REMATCH_REQ <seat> <nick>` | 一局正常结束后某玩家首次发送 `READY` 发起再来一局申请 | 除发起者外的其他客户端 |
| `AVATAR_BEGIN` | `AVATAR_BEGIN <seat> <total_b64_len>` | 新用户入座同步已有玩家头像 / 某座位更新或提交头像时 | 目标客户端 / 全体 |
| `AVATAR_DATA` | `AVATAR_DATA <seat> <b64_chunk>` | 分片传输 `<seat>` 对应的头像 BASE64 数据 | 目标客户端 / 全体 |
| `AVATAR_END` | `AVATAR_END <seat>` | `<seat>` 头像分片传输完成，接收方解码并更新头像 | 目标客户端 / 全体 |
| `MSG` | `MSG <seat> <msg_id> <GLOBAL\|FARMERS>` | 某玩家发送合法预设短消息 | `GLOBAL`=全体；`FARMERS`=仅农民座位（绝不向地主客户端广播） |
| `STATE` | `STATE <phase> <turn> <landlord> <base> <mult> <top> <n0> <n1> <n2> <ls> <lt> <lm> <ll>` | 回应 `SYNC` | 该客户端 |
| `ERR` | `ERR <code> <TEXT>` | 请求被拒绝 | 该客户端 |
| `PONG` | `PONG` | 回应 `PING` | 该客户端 |
| `INFO` | `INFO <text>` | 调试/日志性提示 | 全体 |

### 4.3 字段语义细则

**`SEAT <seat> <nick>`**：`seat ∈ 0,1,2`。座位一旦分配，本局内不变。

**`START <first_bidder>`**：`first_bidder` 为随机选出的首个叫分座位（服务端打日志时可复现 seed）。收到 `START` 即表示新一局开始，客户端应清空上一局 UI 状态。

**`HAND`**：只含本人手牌，升序。出现的时机只有四种：发牌（17 张）、地主拿底牌（20 张）、**本人出牌成功（剩余张数）**、响应 `SYNC`。**每次 `HAND` 都是全量覆盖，不是增量。**

**`COUNT`**：三家手牌数，`n0 n1 n2` 对应座位 0/1/2。**每次 HAND/PLAYED/PASSED 之后服务端都应发**，客户端渲染"剩几张"只依赖它。

**`BID_TURN <seat> <top>`**：`top` = 当前最高叫分（无人叫过时为 0）。
**规则**：轮到你时，你只能 `BID 0` 或 `BID x`（`x > top` 且 `x ∈ {1,2,3}`）。`top==3` 时不可能出现 `BID_TURN`。

**`LANDLORD <seat> <c1> <c2> <c3> <base>`**：`base` = 底分 = 地主的叫分（1/2/3）。三张底牌以升序给出，已并入地主手牌（服务端会随后单独给地主发 `HAND`）。

**`TURN <seat> <lead> <last_seat> <last_type> <last_main> <last_len>`**：
- `lead = 1`：该座位**首出**，可以出任意合法牌型，**不允许 PASS**。此时 `last_seat = -1, last_type = 0, last_main = 0, last_len = 0`。
- `lead = 0`：必须压过上家，或 `PASS`。`last_*` 为当前需要压的那一手（`last_seat` 可能是队友，也可能是对手）。
- 注意：**`lead` 由"上一手是否被两家连续 PASS"决定**，不由座位是不是地主决定。

**`PLAYED <seat> <type> <main> <len> <id>...`**：`id...` 为本次出的牌，升序，个数 = `len`。

> **客户端如何维护自己的手牌**：只有一条规则——**收到 `HAND` 就整份覆盖**。
> 出牌成功后服务端会立刻给本人补一条 `HAND`（见上表），所以客户端**不需要也不应该**自己从数组里删牌。少一处自己改状态，就少一处和服务器不一致的 bug。
> 其他玩家只收 `PLAYED` + `COUNT`，用 `COUNT` 渲染"还剩几张"即可。

**`MULT <value>`**：当前倍数。炸弹/王炸各把倍数 ×2。初值 1。

**`OVER <side> <seat> <base> <mult> <s0> <s1> <s2>`**：
- `side`：0 = 农民方胜，1 = 地主方胜
- `seat`：最后一个出完牌的座位（用于展示）
- `base`：底分；`mult`：最终倍数
- `s0 s1 s2`：三家得分。**当前为 stub，一律 0**（但 `base`/`mult` 是真实值，后续接计分不用改协议）

**`REMATCH_REQ <seat> <nick>`**：
- 仅在一局正常结束（已发送 `OVER`）之后、下一局尚未开始（`START`）之前，收到某人类玩家座位在本局结束后的**首次** `READY` 时触发（首局开局前的初始 `WAITING` 阶段或中途有人断线中止牌局后不触发）。
- `seat ∈ {0, 1, 2}` 为发起再来一局申请的座位号；`nick` 为该玩家的 UTF-8 昵称（不含空白字符；若为空则回退为 `-`）。
- 仅向 `k != seat` 的其他已连接客户端广播，**不回传**给发起请求的客户端本人。
- 同一座位在已准备状态下重复发送 `READY` 保持幂等，**不会**重复广播 `REMATCH_REQ`。
- 若该次 `READY` 刚好使全桌满足开局条件，服务端先向其他客户端发送 `REMATCH_REQ <seat> <nick>`，随即广播 `START`。

**`ERR <code> <TEXT>`**：`TEXT` 为单个 ASCII token（无空格），如 `ERR 2003 CANNOT_BEAT`。见 §6。

**`INFO <text>`**：便于人肉看日志的自由文本，**不保证格式，客户端不得依赖其内容做任何逻辑**。

**`STATE`**：`SYNC` 的应答，把"画一局牌所需的全部公开信息"一次给全，供客户端重建 UI。字段依次为：

```
STATE <phase> <turn> <landlord> <base> <mult> <top> <n0> <n1> <n2> <ls> <lt> <lm> <ll>
      └阶段┘  └该谁┘  └地主┘   └底分┘ └倍数┘ └最高叫分┘ └三家张数┘  └上一手：座位/类型/main/长度┘
```

- `phase`：见 §5.1；`turn` / `landlord`：座位号或 `-1`
- `ls/lt/lm/ll`：等价于 `TURN` 的 `last_seat/last_type/last_main/last_len`；无人出过牌时全为 `-1 0 0 0`
- 应答 `SYNC` 时服务端**同时**给该客户端补一条 `HAND`（手牌是私有的，不能放在广播里）

**`PROBE` / `ROOM <ver> <port> <phase> <occupied> <max_seats> <bots> <host_nick>`**：
- `ver`：协议版本号（`DDZ_PROTOCOL_VERSION`，当前为 `1`）
- `port`：服务端 TCP 监听端口（如 `9527`）
- `phase`：当前阶段（`0`=WAITING, `1`=BIDDING, `2`=PLAYING, `3`=OVER）
- `occupied`：当前已占席位数（已入座人类 + bot），范围 `0..3`
- `max_seats`：最大席位数，固定 `3`
- `bots`：bot 席位数，范围 `0..3`
- `host_nick`：最小号已入座人类玩家的 UTF-8 昵称（不含空白）；若暂无人类入座则为 `-`
- **不占席位约束**：`PROBE` 不占用玩家席位，即使房间已满或正在对局中仍应正常回复 `ROOM`；未 `JOIN` 的探测连接断开时不会广播 `SEAT_LEAVE`，也不会中止对局。

**`AVATAR_BEGIN` / `AVATAR_DATA` / `AVATAR_END`（玩家头像 BASE64 同步）**：
- **载荷格式**：
  - 自定义头像：24-bit（或 32-bit）无压缩 `256x256` Windows BMP 位图（24-bit 标准长度为 `54 + 256 * 256 * 3 = 196662` 字节；原始最大 `262208` 字节，BASE64 最大长度 `349616` 字节）。
  - 无头像回落魔数：原始 ASCII 字节 `"DDZ_DEFAULT_AVATAR"`（18 字节）经 BASE64 编码后为 `"RERaX0RFRkFVTFRfQVZBVEFS"`（24 字符）。接收方解码 BASE64 后若等于该魔数，则回落到基于昵称生成的默认文本头像。
- **C2S 校验（仅限已 `JOIN` 座位；未 `JOIN` 返回 `ERR 1003 NOT_JOINED`）**：
  - `AVATAR_BEGIN <total_b64_len>`：要求 `1 <= total_b64_len <= 349616` 且为 4 的倍数。
  - `AVATAR_DATA <b64_chunk>`：要求处于上传中状态、`b64_chunk` 为合法 BASE64 字符且累计长度不超过 `total_b64_len`；单片上限 440 字符以严格遵守 `DDZ_LINE_MAX = 512`。
  - `AVATAR_END`：要求累计长度恰好等于 `total_b64_len`，且解码后要么等于 `"DDZ_DEFAULT_AVATAR"` 魔数，要么为合法的 256×256 无压缩 BMP。
  - 任一步骤校验失败均返回 `ERR 1002 BAD_COMMAND` 并清理本次未提交缓冲，**不破坏该座位此前已提交的头像**。
- **同步时序**：
  - 玩家 `JOIN` 时服务端先将该座位的头像初始化为 BASE64(`DDZ_DEFAULT_AVATAR`)，回复 `HELLO` 后依次为已有座位 `k != seat` 发送 `SEAT <k> <nick>` 及 `AVATAR_BEGIN/DATA/END`（将老玩家头像同步给新加入客户端），再广播 `SEAT <seat> <nick>`。
  - 客户端收到 `HELLO` 后立即上传本地头像（256×256 BMP 的 BASE64，或无头像时上传 BASE64(`DDZ_DEFAULT_AVATAR`)）；服务端收到合法 `AVATAR_END` 后保存并向全体已入座客户端广播 `AVATAR_BEGIN/DATA/END`（将新用户或更新后的头像广播给其他客户端）。
  - 机器人座位（开房预设或 `ddz_server_fill_bots` 补位）同样初始化为 BASE64(`DDZ_DEFAULT_AVATAR`) 并广播对应的 `AVATAR_BEGIN/DATA/END`。
  - 玩家断开触发 `SEAT_LEAVE <seat>` 时，服务端与客户端同步清理该座位缓存的头像。

**`MSG <msg_id> <GLOBAL|FARMERS>` / `MSG <seat> <msg_id> <GLOBAL|FARMERS>`（预设短消息）**：
- **编译期共享数据源**：服务端与客户端在编译期从同一份预设数据源（`include/messages.h` + `src/messages.cpp`）载入全部短消息 ID 与对应文本。
- **最小报文载荷**：上行 `MSG <msg_id> <GLOBAL|FARMERS>` 与下行 `MSG <seat> <msg_id> <GLOBAL|FARMERS>` 仅传递指令关键字、整数 `msg_id` 与 ASCII 可见范围标识（`GLOBAL` 或 `FARMERS`），绝不在线路上发送自定义或明文短消息正文；客户端收到 `MSG` 后按本地内置 `msg_id` 映射表渲染具体文本。
- **服务端校验顺序**（任何错误均严格无副作用，且不重置出牌/叫分倒计时）：
  1. 未 `JOIN` → `ERR 1003 NOT_JOINED`
  2. 参数数量错误、`msg_id` 非整数，或可见范围不是严格大写的 `GLOBAL` / `FARMERS` → `ERR 1002 BAD_COMMAND`
  3. 当前阶段不在 `{BIDDING, PLAYING}` → `ERR 1005 BAD_PHASE`
  4. `msg_id` 不在编译期预设短消息表内 → `ERR 2006 BAD_MSG_ID`
  5. 可见范围为 `FARMERS` 但当前尚未定地主（`landlord < 0`）或发送者即为地主（`seat == landlord`） → `ERR 2007 FORBIDDEN_SCOPE`
- **角色广播过滤与客户端开关**：
  - `GLOBAL`：向所有已连接座位（`0..2`）广播 `MSG <seat> <msg_id> GLOBAL`。
  - `FARMERS`：仅向已连接的农民座位（`k != landlord`）广播 `MSG <seat> <msg_id> FARMERS`，**绝不向地主客户端发送**。
  - 客户端可在本地设置关闭短消息显示，但服务端始终向有权限接收的客户端广播合法短消息，不感知也不依赖客户端的本地显示开关。

### 4.4 bot 席位

- 启动时用 `--bots <mask>` 把某些座位设为 bot（`mask` 的 bit0/1/2 对应座位 0/1/2）。
- bot **不开 TCP 连接**，由服务端内部驱动，出牌走与真人**完全相同**的校验入口。
- 服务端启动后**立刻**为每个 bot 座位向所有已连接客户端广播 `SEAT <seat> <nick>`，昵称形如 `Bot1`、`Bot2`。
  因此**客户端看 bot 和看真人没有区别，不需要任何特判**——这是刻意的设计，目的是不让 bot 成为代码里的第二条分支。
- bot 座位**自动 READY**，真人不必等它准备。
- bot 不会收 `HAND` / `BID_TURN` / `TURN` 这类定向消息，它只被 `ddz_bot_decide()` 调用。
- 若某座位被设为 bot 而真人又来 `JOIN`：真人被分配到下一个空座位；没有空位则 `ERR 1010`。

---

## 5. 状态机与时序

### 5.1 阶段（`phase`，出现在 `STATE` 中）

```
0 WAITING   等人 / 等 READY
1 BIDDING   叫分中
2 PLAYING   出牌中
3 OVER      本局已结束，等待下一局 READY
```

### 5.2 转移图

```
WAITING ──三人齐且全部 READY──→ START → BIDDING
BIDDING ──出现地主（叫 3 或三人叫完）──→ LANDLORD → PLAYING
BIDDING ──三人全叫 0──→ REDEAL → 自动重新 START（不需重新 READY）
PLAYING ──某人手牌为 0──→ OVER
OVER    ──三人再次 READY──→ START
任意阶段 ──有人断开──→ 中止本局（见 5.4）
```

### 5.3 叫分规则（**已定稿**）

1. 由 `START` 给出的 `first_bidder` 起，按 `0→1→2→0` 顺序，**每人一次**机会。
2. 轮到时只能 `BID 0`（不叫）或 `BID x`，其中 `x > top`，`x ∈ {1,2,3}`。
   - **这就是"抢地主"的实现**：后叫者叫出更高的分，等价于抢到地主资格；不存在独立的"抢/不抢"二值回合。
3. 有人叫到 **3 分**：立即结束叫分，该玩家为地主（不论后面还有没有人）。
4. 三人叫完：`top` 最高者（且 `top > 0`）为地主；`top == 0` 则流局 `REDEAL`。
5. 地主获得 3 张底牌，手牌 20 张，先出牌。

### 5.4 异常与断线（v1 从简）

| 情况 | 行为 |
|---|---|
| 对端断开 / 关闭窗口 | 服务端释放该座位，广播 `SEAT_LEAVE`；若在局中，**中止本局**：广播 `INFO` 并把所有人置回 `WAITING` |
| 超时 | 服务端单回合倒计时超时：叫分阶段默认 20 秒（`DDZ_BID_TIMEOUT_SEC`）自动执行 `BID 0`；出牌阶段默认 30 秒（`DDZ_PLAY_TIMEOUT_SEC`），无论是否首出均默认执行 `PASS`（不会自动出牌）——非首出（`lead=0`）按常规 `PASS` 处理，首出（`lead=1`）广播 `PASSED <seat>` 并将首出权移交下一家（`TURN <next_seat> 1 -1 0 0 0`）。手动 `PASS` 在首出时仍返回 `ERR 2004 MUST_BEAT`。超时动作通过既有 `BID_DONE` / `PASSED` / `TURN` 消息广播，无效命令不会重置计时器 |
| 非法消息 | 回 `ERR`，**不改变任何状态**，连接保持 |
| 重复 `JOIN` | 回 `ERR 1012 ALREADY_JOINED` |
| 座位满 | 回 `ERR 1010 ROOM_FULL` 并关闭连接 |
| 行超长 / 解析失败 | `ERR 1001` + 关闭连接 |

> **实现硬要求**：任何 `ERR` 都必须是"无副作用"的。校验顺序为：阶段对不对 → 是不是你的回合 → 参数是否合法 → 牌是否在你手上 → 牌型是否成立 → 能不能压过上家。任何一步失败都直接返回，不动状态。

---

## 6. 错误码

| code | TEXT | 含义 | 会否关连接 |
|---|---|---|---|
| 1001 | `LINE_TOO_LONG` | 行超过 512 字节 | 是 |
| 1002 | `BAD_COMMAND` | 未知命令 / 参数个数不对 / 数字非法 | 否 |
| 1003 | `NOT_JOINED` | 尚未 `JOIN` 就发其它命令 | 否 |
| 1004 | `NOT_YOUR_TURN` | 不是你的回合 | 否 |
| 1005 | `BAD_PHASE` | 当前阶段不接受该操作（如出牌阶段发 `BID`） | 否 |
| 1010 | `ROOM_FULL` | 座位已满 | 是 |
| 1011 | `BAD_SEAT` | 座位号越界（内部/机器人席位用） | 否 |
| 1012 | `ALREADY_JOINED` | 重复 `JOIN` | 否 |
| 2001 | `BAD_COMBO` | 不构成合法牌型（张数不对、顺子有 2、带牌不合法…） | 否 |
| 2002 | `CARD_NOT_OWNED` | 出的牌不在自己手上（含重复 id） | 否 |
| 2003 | `CANNOT_BEAT` | 牌型合法但压不过上家 | 否 |
| 2004 | `MUST_BEAT` | 首出必须出牌，不能 `PASS` | 否 |
| 2005 | `BAD_BID` | 叫分不在 `{0,1,2,3}` 或不高于当前 `top` | 否 |
| 2006 | `BAD_MSG_ID` | 预设短消息 ID 不存在 | 否 |
| 2007 | `FORBIDDEN_SCOPE` | 无权向该可见范围发送短消息（如地主或未定地主时发送 `FARMERS`） | 否 |
| 9001 | `INTERNAL` | 服务端内部错误 | 否 |

---

## 7. 完整交互示例

3 人：`alice`(座位 0)、`bob`(1)、`carol`(2)。`S→all` 表示广播给三个连接。

```text
# 入座
C(alice) → JOIN alice
S→alice   HELLO 1 0
S→all     SEAT 0 alice

C(bob)   → JOIN bob
S→bob     HELLO 1 1
S→all     SEAT 1 bob

C(carol) → JOIN carol
S→carol   HELLO 1 2
S→all     SEAT 2 carol

# 准备开局（三人各发一条 READY）
C×3      → READY
S→all     START 1                     # 座位 1 先叫分
S→0       HAND 0 1 5 7 9 11 13 18 20 22 26 31 33 35 44 46 48   # 仅 alice 收到（17 张，升序）
S→1       HAND ...                    # 仅 bob
S→2       HAND ...                    # 仅 carol
S→all     COUNT 17 17 17

# 叫分（1/2/3 分制，"抢"体现在必须叫更高）
S→all     BID_TURN 1 0
C(bob)   → BID 1
S→all     BID_DONE 1 1
S→all     BID_TURN 2 1
C(carol) → BID 3                      # 叫满 3 分，立即定地主
S→all     BID_DONE 2 3
S→all     LANDLORD 2 7 33 51 3        # 底分 = 3，底牌 3 张公开
S→2       HAND <20 张，升序>
S→all     COUNT 17 17 20
S→all     TURN 2 1 -1 0 0 0           # 地主首出

# 出牌
C(carol) → PLAY 0 1 2 3 4
S→all     PLAYED 2 6 0 5 0 1 2 3 4    # 顺子 3-4-5-6-7，main=0
S→carol   HAND <剩余 15 张>            # 出牌者收到的全量手牌
S→all     COUNT 17 17 15
S→all     TURN 0 0 2 6 0 5

C(alice) → PASS
S→all     PASSED 0
S→all     TURN 1 0 2 6 0 5

C(bob)   → PLAY 13 26 39 0
S→all     PLAYED 1 7 0 4 0 13 26 39   # 炸弹（四个 3）
S→bob     HAND <剩余 13 张>
S→all     MULT 2
S→all     COUNT 17 13 15
S→all     TURN 2 0 1 7 0 4

C(carol) → PASS
S→all     PASSED 2
S→all     TURN 0 0 1 7 0 4

C(alice) → PASS
S→all     PASSED 0
S→all     TURN 1 1 -1 0 0 0           # 两家连续 PASS → bob 重新首出

# …（中间若干回合，格式相同，略；此时 bob 只剩最后 1 张，carol 剩 3 张，alice 剩 5 张）

C(bob)   → PLAY 12                       # bob 出完最后一张
S→all     PLAYED 1 1 12 1 12
S→bob     HAND                          # 空手牌 → 直接发 "HAND" 后面不带 id
S→all     COUNT 5 0 3
S→all     OVER 0 1 3 2 0 0 0            # 农民方胜（side=0），底分 3，倍数 2；得分为 stub

# 一局结束，回到 WAITING，三人重新 READY 可开下一局
```

### 非法操作的应答示例

```text
# 不是你的回合
C(alice) → PLAY 0
S→alice   ERR 1004 NOT_YOUR_TURN

# 牌型不合法（两张不同点数的单牌）
C(x)     → PLAY 0 1
S→x       ERR 2001 BAD_COMBO

# 压不过上家
C(x)     → PLAY 6
S→x       ERR 2003 CANNOT_BEAT

# 首出想 PASS
C(landlord) → PASS
S→landlord  ERR 2004 MUST_BEAT
```

---

## 8. 牌型比较规则摘要

（完整规则见 `03-规则说明.md`，此处只列协议相关的语义）

| 情形 | 判定 |
|---|---|
| 首出（`lead=1`） | 任意合法牌型均可 |
| 同 `type` 同 `len` | 比 `main`，大者胜；`main` 相同 → 不成立（不能用同样大小的牌压） |
| 炸弹（type 7） vs 非炸弹 | 炸弹胜 |
| 炸弹 vs 炸弹 | 比 `main` |
| 王炸（type 8） | 压一切 |
| 王炸 vs 王炸 | 不存在两副王炸（只有一副牌），不会发生 |
| 顺子 | 必须 `type` 与 `len` 都相同才可比 |
| 连对 | `type=9`，必须 `type` 与 `len` 都相同，比 `main` |
| 飞机（纯/带单/带对） | `type=10/11/12`；变体不同直接不可压，同变体还必须 `len` 相同 |
| 四带二 | `type=13`，`len` 恒为 6，比 `main`（四张的 rank）；炸弹照样能压四带二 |
| 飞机/连对/四带二被炸弹压 | 炸弹胜（飞机、连对、四带二也照样被炸） |

**「两家连续 PASS 后由最后出牌者重新首出」**的判定完全由服务端负责，客户端只看 `TURN` 里的 `lead` 字段。

---

## 9. 本版明确不做

- 明牌、加倍、春天/反春（倍数只由炸弹/王炸贡献）
- 托管、观战、多房间、重连恢复（`SYNC` 只做 UI 重建，不做断线续局）
- 计分的真实数值（`OVER` 里 `s*` 恒为 0）

---

## 10. 协议变更记录

| 版本 | 变更 |
|---|---|
| v1 | 初版。叫分 1/2/3，阵营胜负，文本行协议，无独立抢地主阶段 |
| v1.1 | 新增牌型 `type 9..12`：连对、飞机、飞机带单、飞机带对。字段与消息格式不变 |
| v1.2 | 新增牌型 `type 13`：四带二（4 张同点数 + 2 张任意单牌，6 张）。字段与消息格式不变 |
| v1.3 | 新增局域网房间探测指令 `PROBE` 与应答 `ROOM`（支持 TCP 未入座探测与同端口 UDP 广播发现） |
| v1.4 | 新增服务端单回合超时自动推进：叫分默认 20s 自动不叫，出牌默认 30s 统一自动 `PASS`（首出超时广播 `PASSED` 并将首出权移交下一家，不自动出牌）；协议版本号仍为 `1` |
| v1.5 | 新增再来一局申请广播 `REMATCH_REQ <seat> <nick>`：一局正常结束后收到玩家首次 `READY` 时，向除发起者外的其他客户端广播该消息；协议版本号仍为 `1` |
| v1.6 | 新增分片头像同步指令 `AVATAR_BEGIN` / `AVATAR_DATA` / `AVATAR_END`：支持 256×256 无压缩 BMP 位图及无头像魔数 `DDZ_DEFAULT_AVATAR` 的 BASE64 传输与入座/更新广播；保持 `DDZ_LINE_MAX = 512` 与 `DDZ_PROTOCOL_VERSION = 1` |
| v1.7 | 新增预设短消息指令 `MSG <msg_id> <GLOBAL\|FARMERS>` 与广播 `MSG <seat> <msg_id> <GLOBAL\|FARMERS>`：服务端与客户端编译期共享预设短消息表，服务端校验地主权限并过滤 `FARMERS` 广播（绝不发给地主），错误码新增 `2006 BAD_MSG_ID` 与 `2007 FORBIDDEN_SCOPE`；`DDZ_PROTOCOL_VERSION` 仍为 `1` |
