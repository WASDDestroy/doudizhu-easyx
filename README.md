# 斗地主（C++ / EasyX）— 服务端

大学作业向的斗地主联机服务端。**服务端不管画面**，是一个独立控制台进程；
EasyX 客户端、局域网里的其他玩家、本机 AI bot 都是它的客户端。

- 服务端零 EasyX 依赖，可无界面运行、可自动化测试
- `src/gui/` 提供完整的 EasyX 图形客户端（主菜单 + 牌桌 + 出牌交互 + 音乐/音效）
- 协议是纯文本行协议，可以用 `telnet` 手敲验证
- 对外接口是 C 风格的（`extern "C"`、无 STL），只有面向过程基础的开发成员也能直接调用

---

## 1. 构建

不需要 CMake，不需要 make，统一通过 `build.bat` / `build.ps1` 进行多核并行与增量编译：

```bat
build.bat                       :: Release 全量构建（-O2，含完整单元测试）
build.bat all debug             :: Debug 全量构建（-O0 -g，跳过单元测试）
build.bat server debug          :: 只建 Debug 服务端（跳过单元测试）
build.bat client debug          :: 只建 Debug 图形客户端（跳过单元测试）
build.bat console debug         :: 只建 Debug 控制台客户端（跳过单元测试）
build.bat test                  :: 只跑单元测试（可附加 combo/game 等过滤）
build.bat clean                 :: 清掉 build\（可附加 debug/release）
```

产物分变体存放在 `build\<variant>\`（`build\debug\` 或 `build\release\`）下：`ddz_server.exe`、`ddz_console.exe`、`ddz_client.exe` 及各 `test_*.exe`。
VSCode 里 `Ctrl+Shift+B` 默认走 `build: all (release)`。

依赖：MinGW g++（暂时硬编码本机 `C:\mingw64\bin\g++.exe`，14.3.0）+ 系统自带 winsock2。

---

## 2. 跑起来

**一个人 + 两个 bot：**

```bat
build\release\ddz_server.exe --bots 6 --verbose
:: 打开两个 build\release\ddz_console.exe（或队友的 GUI），各自 JOIN
```

GUI 启动后在主菜单选择「单人（本机服务端 + 两个 AI）」或「局域网房间」；连上会自动 READY。
叫分时点分数，出牌时点牌选中，再点「出牌」；「提示」会自动选一手合法牌，「不要」过牌。
选牌、出牌、不要、叫分、轮到你、炸弹/王炸、胜负都有卡通音效，另有循环播放的轻快背景音乐；
设置页可以分别调音乐/音效音量或整体静音，牌局内按 `M` 也可以快速静音。
音效与 BGM 均为原创合成，风格参考欢乐斗地主的欢快感。

**三个 bot 自娱自乐（回归测试用）：**

```bat
build\release\ddz_server.exe --bots 7 --seed 42
:: 终端会不停打印 [game] round N over: ...
```

**一个假人客户端（用 bot 逻辑自动打一局）：**

```bat
build\release\ddz_console.exe --port 9527 --nick alice --rounds 1
```

**手敲协议**（不需要任何客户端）：

```bat
telnet 127.0.0.1 9527
JOIN alice
READY
```

服务端启动时会打印本机局域网 IP，队友连那个地址即可（首次运行注意 Windows 防火墙放行）。

### 命令行参数

| 参数 | 说明 |
| --- | --- |
| `--port <n>` | 监听端口，默认 9527 |
| `--bots <mask>` | bot 席位掩码 0..7，bit0/1/2 对应座位 0/1/2 |
| `--first <seat>` | 固定首个叫分座位 0..2，默认随机 |
| `--seed <n>` | 洗牌种子，0 = 用时间。固定 seed 可复现整局 |
| `--verbose` | 打印每一条收发的协议行 |

客户端是窗口程序，没有命令行参数：服务器地址、端口、昵称以及音乐/音效音量都在界面里配置。

---

## 3. 已经实现的能力

| 需求 | 实现位置 | 说明 |
| --- | --- | --- |
| 本机服务端 + 局域网暴露 | `src/net/tcp.cpp`、`src/server/room.cpp` | TCP，非阻塞 select，明文 |
| EasyX 图形客户端 | `src/gui/` | 主菜单、局域网房间、牌桌、叫分/选牌/出牌/提示、结算与再来一局 |
| 客户端音乐/音效 | `src/gui/sound.cpp`、`src/gui/sounds/` | 循环 BGM + 卡通音效，WAV 以资源形式内嵌进 exe，可分别调音量或整体静音 |
| 本机 AI bot | `src/bot/simple_bot.cpp` | 走与真人**完全相同**的校验入口，不是第二套逻辑 |
| 核心牌型 | `src/rules/combo.cpp` | 单张/对子/三张/三带一/三带二/顺子/连对/飞机（纯、带单、带对）/四带二/炸弹/王炸 |
| 出牌合法性 | `src/rules/combo.cpp` | 牌型 + 压制关系，固定 7 步校验顺序 |
| 胜负判定 | `src/server/game.cpp` | 阵营制：地主出完地主胜，**任一农民**出完农民胜 |
| 叫地主 | `src/server/game.cpp` | 标准 1/2/3 分制；后叫者必须叫更高分（这就是"抢"） |
| 底分/倍率 | `src/server/game.cpp` | **stub**：`base`/`mult` 真实维护，三家得分恒为 0 |

---

## 4. 目录

```text
include/            对外头文件（C 风格，无 STL）
  ddz_protocol.h      牌值、牌型、阶段、错误码 —— 三方共享
  ddz_rules.h         规则层 API（服务端 + GUI 共用）
  ddz_client.h        GUI 队友唯一要用的接口
  ddz_server.h        服务端入口
  ddz_bot.h           AI 接口
src/
  rules/combo.cpp     牌型识别 / 比较 / 校验 / 提示（纯函数）
  rules/deck.cpp      一副牌与可复现洗牌
  net/tcp.cpp         winsock 封装（只搬字节，不认识牌）
  server/game.cpp     牌局状态机（不知道 socket 存在）
  server/room.cpp     座位、连接、广播、bot 驱动
  server/main.cpp     控制台入口
  client/client.cpp   客户端库（内部收包线程 + 事件队列 + 本地镜像）
  bot/simple_bot.cpp  ~100 行 AI
  gui/                EasyX 图形客户端（页面 / 控件 / 音频）
demo/console_client/ 纯 C 写的参考客户端（自动打完整局）
tests/               规则表驱动单测 + 状态机测试 + C 兼容性检查
docs/                协议规范 / 接口约定 / 规则说明
```

分层原则：**`rules` 不知道有网络，`net` 不知道有牌，`game` 不知道有 socket。**

---

## 5. 文档

| 文件 | 内容 |
| --- | --- |
| [docs/00-调研-服务端实现组织因素.md](docs/server_side_investigation.md) | 为什么这样分层、考虑了哪些组织因素、拍板结论 |
| [docs/01-协议规范.md](docs/protocol_definition.md) | **三方契约**：分帧、牌编号、消息集、状态机、错误码、完整示例 |
| [docs/02-接口约定.md](docs/interface_conventions.md) | 给队友的 C 接口约定、主循环骨架、构建方式 |
| [docs/03-规则说明.md](docs/rule_notes.md) | **唯一实现口径**：牌型边界、比较、轮转、胜负、倍数 stub |

协议与规则以文档为准；要改先改文档。

---

## 6. 给 GUI 队友的接入三步

1. 把 `include/` `src/client` `src/net` `src/rules` 加进你的编译
2. `ddz_client_connect(c, "127.0.0.1", 9527, "你的名字")`
3. 游戏循环里 `ddz_client_poll()` 取事件 → 用 `ddz_client_*` 查询画图 → `Sleep(10)`

骨架和错误码→中文提示对照表在 [docs/02-接口约定.md](docs/interface_conventions.md) §4.5、§7。
`demo/console_client/main.c` 是一个能跑完整局的纯 C 参考实现。

---

## 7. 还没做

- 真实计分（`ddz_calc_score` 恒返回 0）、春天/反春
- 超时判负、断线重连、多房间、观战
- 动画质量、分辨率等设置项仍是占位，只有音量/静音真实生效
