# AGENTS.MD —— 斗地主（C++ / EasyX）开发指南

本文件面向参与本仓库开发与审查的开发者及 AI 代理，明确仓库目录结构、构建方式、核心开发规范与静态检查（Lint）标准。

---

## 1. 仓库结构与分层边界

本项目采用**客户端 / 服务端分离**架构，核心分层原则为：
> **`rules` 不知道有网络，`net` 不知道有牌，`game` 不知道有 socket；服务端零 EasyX 依赖。**

```text
doudizhu-easyx/
├─ include/                     # 对外 C 风格公共头文件（三方契约，无 STL / OOP）
│  ├─ ddz_protocol.h            # 牌值编号 (0..53)、牌型枚举、阶段枚举、错误码、长度上限
│  ├─ ddz_rules.h               # 规则层纯函数 API（服务端与客户端共用）
│  ├─ ddz_client.h              # 客户端库不透明句柄 API（轮询模式 ddz_client_poll）
│  ├─ ddz_server.h              # 服务端句柄 API（配置、启动、停止、补位机器人）
│  └─ ddz_bot.h                 # AI 决策接口（ddz_bot_bid / ddz_bot_decide）
├─ src/
│  ├─ rules/                    # 纯函数规则层（禁止 IO、socket、线程、EasyX）
│  │  ├─ combo.cpp              # 牌型识别、比较、校验、出牌提示
│  │  └─ deck.cpp               # 54 张牌初始化与 xorshift32 可复现洗牌
│  ├─ net/                      # Winsock2 非阻塞 TCP 行传输封装（只搬运字节，不认识牌）
│  │  ├─ tcp.h
│  │  └─ tcp.cpp
│  ├─ server/                   # 服务端实现（零 EasyX 依赖）
│  │  ├─ game.h / game.cpp      # 牌局状态机（不知道 socket 与 bot 存在，失败无副作用）
│  │  ├─ room.cpp               # 单线程 select 事件循环、座位管理、广播、bot 驱动
│  │  └─ main.cpp               # 独立控制台服务端入口（ddz_server.exe）
│  ├─ bot/
│  │  └─ simple_bot.cpp         # 本地 AI 实现，与真人玩家走完全相同的规则校验入口
│  ├─ client/
│  │  └─ client.cpp             # 客户端库实现（内部收包线程 + 事件队列 + 本地镜像）
│  └─ gui/                      # EasyX 图形客户端（面向过程 C 风格结构与自由函数）
│     ├─ main.cpp               # WinMain 与主消息/绘图循环
│     ├─ app_state.h            # 全局状态 AppState / AppSettings / LanConfig
│     ├─ ui_common.h / .cpp     # 颜色常量、UiRect、UTF-8/宽字符转换、窗口模式切换
│     ├─ sound.h / .cpp         # waveOut 音频通道（循环 BGM + 多槽位音效）
│     ├─ resource.h / .rc       # WAV 音效与 BGM 资源定义
│     ├─ sounds/                # 14 个内嵌 .wav 音频资源
│     ├─ scaffold_menu.h / .cpp # 菜单类页面左右分栏脚手架
│     ├─ scaffold_game.h / .cpp # 牌桌布局与背景绘制脚手架
│     ├─ page_menu.h / .cpp     # 主菜单与局域网开房/加房面板
│     ├─ page_settings.h / .cpp # 设置页（音量、静音、屏幕模式及占位项）
│     ├─ page_credits.h / .cpp  # 制作人员与架构说明页
│     ├─ page_game.h / .cpp     # 牌局交互、动画与网络事件响应
│     └─ widgets/               # 9 类基础 UI 控件（纯数据 struct + 自由函数）
│        ├─ widget_types.h
│        ├─ widget_avatar.h / .cpp
│        ├─ widget_button.h / .cpp
│        ├─ widget_card.h / .cpp
│        ├─ widget_checkbox.h / .cpp
│        ├─ widget_dropdown.h / .cpp
│        ├─ widget_hand.h / .cpp
│        ├─ widget_slider.h / .cpp
│        ├─ widget_textview.h / .cpp
│        └─ widget_timer.h / .cpp
├─ demo/
│  └─ console_client/
│     └─ main.c                 # 纯 C99 编写的无 GUI 参考客户端（ddz_console.exe）
├─ tests/
│  ├─ c_compat.c                # 用 gcc -std=c99 验证 include/*.h 的纯 C 兼容性
│  ├─ test_combo.cpp            # 牌型识别、比较、校验、提示单测
│  ├─ test_game.cpp             # 状态机错误码顺序、无副作用及 200 局自动对局测试
│  └─ easyx_smoke.cpp           # EasyX 工具链冒烟测试（独立编译用，未纳入 build.bat 默认目标）
├─ docs/                        # 规范文档（代码与文档冲突时以文档为准，改代码前先改文档）
│  ├─ protocol_definition.md    # 文本行协议规范 v1（含 v1.1/v1.2 牌型扩展）
│  ├─ interface_conventions.md  # 对外 C 接口约定与接入骨架
│  ├─ rule_notes.md             # 规则唯一实现口径与测试边界
│  └─ server_side_investigation.md
├─ .vscode/tasks.json           # VSCode 构建任务（统一转发到 build.bat -> build.ps1）
├─ build.ps1                    # 并行增量构建脚本（兼容 PowerShell 5.1 / 7，输出至 build\<variant>\）
└─ build.bat                    # 构建包装入口（纯 ASCII + CRLF，转发至 build.ps1）
```

> 说明：当前 `build.ps1` 通过 `$GuiExtra` 将 `src/server/room.cpp`、`src/server/game.cpp`、`src/bot/simple_bot.cpp` 一并链接进 `ddz_client.exe`，用于支持客户端内「单人模式」和「局域网房主本机开服」；即便同进程启动服务端，游戏对局通信依然通过 `127.0.0.1` TCP 文本协议完成。

---

## 2. 构建方式

本项目**不使用 CMake 或 make**，统一通过根目录 [`build.ps1`](build.ps1)（由 [`build.bat`](build.bat) 转发调用，兼容 PowerShell 5.1 与 PowerShell 7）驱动 MinGW-W64 工具链执行多核并行与 `.d` 头文件级增量编译。

### 2.1 环境依赖

- 编译器与资源工具（需在 `PATH` 中）：`g++.exe`、`gcc.exe`、`windres.exe`（MinGW-W64，`-std=c++17` / `-std=c99`）
- Shell：Windows 自带 PowerShell 5.1（亦兼容 PowerShell 7+ `pwsh`）
- 系统库：Windows Winsock2（`-lws2_32`）
- 客户端图形/音频库：EasyX + Windows GDI/多媒体库（`-leasyxw -lgdi32 -lole32 -lwinmm`）

### 2.2 常用构建命令

在仓库根目录执行（`build.bat` 与 `.\build.ps1` 参数完全一致）：

```bat
build.bat                       :: 默认 Release 全量构建（-O2，构建全部目标并运行完整单元测试）
build.bat all debug             :: Debug 全量构建（-O0 -g，构建全部目标，跳过单元测试）
build.bat server debug          :: 仅构建服务端 build\debug\ddz_server.exe（跳过单元测试）
build.bat client debug          :: 仅构建图形客户端 build\debug\ddz_client.exe（跳过单元测试；别名 gui）
build.bat console debug         :: 仅构建控制台客户端 build\debug\ddz_console.exe（跳过单元测试）
build.bat client release        :: 构建客户端并执行完整单元测试（任何 target 选 release 均运行完整测试）
build.bat test [debug|release]  :: 仅构建并运行全部单元测试（可选附加单个测试名如 combo、rematch）
build.bat clean [debug|release] :: 删除 build\（指定 variant 时仅删除 build\<variant>\）
```

VSCode 用户可直接按 `Ctrl+Shift+B` 触发 `.vscode/tasks.json` 中的默认任务 `build: all (release)`，或在任务面板选择 `build: client (debug)`、`build: server (debug)` 等变体任务。

### 2.3 构建产物（位于 `build\<variant>\`，`<variant>` 为 `debug` 或 `release`）

| 产物 | 目标 | 链接参数 / 说明 |
| --- | --- | --- |
| `build\<variant>\ddz_server.exe` | 独立控制台服务端 | `-mconsole -lws2_32`，绝不链接 EasyX |
| `build\<variant>\ddz_console.exe` | 纯 C 参考客户端 | `demo\console_client\main.c` 以 `gcc -std=c99` 编译后与客户端/规则/网络/bot 链接 |
| `build\<variant>\ddz_client.exe` | EasyX 图形客户端 | `-DUNICODE -D_UNICODE -mwindows`，链接 `build\<variant>\obj\gui_res.o` 与 `-leasyxw -lgdi32 -lole32 -lwinmm -lws2_32` |
| `build\<variant>\obj\tests\c_compat.o` | C 兼容性探针 | `gcc -std=c99 -Wall -c tests\c_compat.c` |
| `build\<variant>\test_combo.exe` | 规则层单测 | `tests\test_combo.cpp` + `src\rules\combo.cpp` |
| `build\<variant>\test_game.exe` | 状态机单测 | `tests\test_game.cpp` + `game.cpp` + `combo.cpp` + `deck.cpp` + `simple_bot.cpp` |
| `build\<variant>\test_lan_scan.exe` | 局域网发现单测 | `tests\test_lan_scan.cpp` + `room.cpp` + `game.cpp` + `simple_bot.cpp` + `SHARED_SRC` |
| `build\<variant>\test_async_connect.exe` | 异步连接单测 | `tests\test_async_connect.cpp` + `room.cpp` + `game.cpp` + `simple_bot.cpp` + `SHARED_SRC` |
| `build\<variant>\test_rematch.exe` | 再来一局单测 | `tests\test_rematch.cpp` + `room.cpp` + `game.cpp` + `simple_bot.cpp` + `SHARED_SRC` |
| `build\<variant>\test_display_monitor.exe` | 显示器枚举单测 | `tests\test_display_monitor.cpp` + `display_monitor.cpp` + `settings_store.cpp` + `-luser32` |

### 2.4 构建注意事项

1. **`build.bat` 与 `build.ps1` 必须保持纯 ASCII + CRLF 换行**：`cmd.exe` 与 PowerShell 5.1 默认按系统 ANSI 代码页解析无 BOM 脚本，包含中文注释会导致乱码或语法报错；且 `build.ps1` 禁止使用仅 PowerShell 7 支持的语法（如 `ForEach-Object -Parallel`、`?:`、`??`、`&&`/`||`）。
2. **显式源文件列表**：`build.ps1` 使用显式变量（`$SrvSrc`、`$GuiSrc`、`$GuiExtra`、`$SharedSrc`），新增 `.cpp` 文件时必须同步加入对应列表。
3. **头文件包含顺序**：`<winsock2.h>` 必须在 `<windows.h>` 和 `<easyx.h>` 之前包含，否则触发 `#warning Please include winsock2.h before windows.h`。
4. **C 兼容性校验**：`g++` 会把 `.c` 当作 C++ 编译，验证对外头文件无 C++ 成分必须使用 `gcc -std=c99 -c`（即 `build.bat test` 中的 `c_compat.c`）。

---

## 3. 开发要求

### 3.1 客户端规范（`src/gui/`、`src/client/`、`demo/console_client/` 及编入客户端的模块）

**客户端避免使用 OOP、STL 和现代 C++ 特性，除非在与 EasyX 交互时必须使用。**

1. **避免面向对象（OOP）**：
   - 禁止定义 `class`、继承、虚函数 / 多态、`public` / `private` / `protected` 访问控制、成员函数、构造/析构函数、运算符重载或 `this` 语义。
   - 统一采用**纯数据 `struct` + 面向过程自由函数**（如 `widget_button_init(WidgetButton* b, ...)`、`page_game_update(PageGame* pg, ...)`）。
2. **避免使用 STL**：
   - 禁止使用 `<vector>`、`<string>`、`<deque>`、`<map>`、`<set>`、`<unordered_map>`、`<algorithm>`、`<memory>`、`<functional>`、`<iostream>`、`<sstream>`，以及 C++ 标准并发库 `<thread>`、`<mutex>`、`<atomic>`、`<chrono>` 等。
   - 使用定长数组（如 `int cards[DDZ_MAX_HAND]`）、C 字符/宽字符数组与 C 标准库函数（`<stdio.h>`、`<stdlib.h>`、`<string.h>`、`<wchar.h>`、`<stdint.h>`）；若确实需要多线程同步（如 `src/client/client.cpp` 的后台收包线程与事件队列），应使用固定环形数组 + Win32 原语（`CreateThread`、`CRITICAL_SECTION`、`Sleep`）而非 `std::thread` / `std::mutex` / `std::deque`。
3. **避免使用现代 C++ 特性**：
   - 禁止使用 `auto`、Lambda 表达式（`[...](...) { ... }`）、`nullptr`、`constexpr`、模板（`template`）、范围 `for`、`enum class`、引用参数（`T&`）、C++ 类型转换（`static_cast` / `reinterpret_cast` / `const_cast` / `dynamic_cast`）、`new` / `delete`、`bool` / `true` / `false`（改用 `int` 与 `0`/`1`，C 头文件用 `NULL`），以及 `<cstdio>`/`<cstring>`/`std::*` 风格（优先使用 `<stdio.h>`/`<string.h>`）。
4. **唯一例外：与 EasyX 交互的必要边界**：
   - 因 `easyx.h` 内含 `#error EasyX is only for C++`，客户端源码虽为 `.cpp` 编译单元，但只允许在**必须与 EasyX API 交互**的最小边界使用 C++ 元素，例如：
     - EasyX 类型与对象（如 `IMAGE`、`ExMessage`、`COLORREF`、`LOGFONTW` 等）；
     - 必须匹配的 EasyX C++ 函数签名（如 `InputBox(..., bool bOnlyOk)` 传入 `false`，或直接用 `0` 若兼容，以及 `loadimage`/`putimage` 传入 `IMAGE*`）。
   - 除上述 EasyX 交互边界外，所有业务逻辑、控件封装、网络客户端库与共享模块都应保持纯粹的 C 风格面向过程写法。
5. **UI 单线程事件模型**：
   - 所有 EasyX 绘图与窗口 API 仅允许在主线程调用，禁止跨线程回调；客户端通过主循环每帧调用 `ddz_client_poll()` 拉取事件。

### 3.2 服务端规范（`include/`、`src/server/`、`src/net/`、`src/rules/`、`src/bot/`）

**服务端暴露 C 风格 API，并使用纯文本协议与客户端通信。**

1. **暴露 C 风格 API**：
   - 所有对外头文件（`include/*.h`）必须使用 `#ifdef __cplusplus extern "C" { #endif` 包裹，仅使用 C99 兼容语法，确保 `gcc -std=c99` 编译零警告通过。
   - 使用不透明指针句柄（如 `typedef struct DdzServer DdzServer;`）+ `ddz_<模块>_<动作>` 自由函数。
   - 不暴露 `class`、STL 类型、异常或跨线程回调；调用方提供输出缓冲区 `(out, cap)`；错误统一返回 `0` 或负数/`DDZ_ERR_*` 错误码，并通过 `*_last_error()` 获取文本描述。
2. **使用纯文本协议与客户端通信**：
   - 服务端与客户端之间通过 TCP 明文行协议交互（`\n` 分帧，接收方丢弃 `\r`，单行上限 `DDZ_LINE_MAX = 512` 字节）。
   - 命令关键字全大写（`JOIN`、`READY`、`BID`、`PLAY`、`PASS`、`SYNC`、`PING`、`QUIT` 等），参数以空白符分隔；协议字符集保持纯 ASCII（昵称 UTF-8 且不含空白），禁止在协议文本中出现中文（中文提示由客户端依据错误码映射）。
   - 客户端对牌局的操作与状态同步必须通过文本协议完成，禁止客户端绕过协议直接读写服务端内部状态；服务端保持权威校验，错误响应保证无副作用。
   - 协议与规则变更必须遵循“先改 `docs/` 文档，再改代码”。

---

## 4. Lint 与合规检查指南

每次修改代码后，应执行以下两类检查：

1. **编译与 C99 兼容性检查**：
   ```bat
   build.bat test
   ```
   确认 `tests\c_compat.c` 在 `gcc -std=c99` 下编译通过，且 `test_combo.exe` 与 `test_game.exe` 全部用例通过。
2. **OOP / STL / 现代 C++ 静态扫描**：
   检查 `src/`、`include/`、`demo/`、`tests/` 下源码是否出现以下模式，并人工核对是否属于 EasyX 交互必需边界：
   - **OOP**：`\b(class|virtual|override|public:|private:|protected:|this->)\b`
   - **STL / C++ 库**：`#include\s*<(vector|string|deque|map|set|unordered_map|thread|mutex|atomic|chrono|algorithm|memory|functional|iostream|sstream|new)>` 及 `std::`（含 `<cstdio>`/`<cstring>`/`<cstdlib>`/`<cstdarg>`/`<ctime>` 等）
   - **现代 C++ / 非 C 用法**：`\b(template|namespace|using|auto|nullptr|constexpr|enum\s+class|static_cast|reinterpret_cast|const_cast|dynamic_cast|new|delete|bool|true|false)\b`、Lambda 表达式 `\[.*\]\s*\(`、引用参数
   - **注意**：`src/server/room.cpp`、`src/server/game.cpp`、`src/bot/simple_bot.cpp`、`src/net/tcp.cpp`、`src/rules/combo.cpp` 均会被 `build.bat` 编入客户端 `ddz_client.exe`，同样受客户端禁止 STL / 现代 C++ 约束的审计范围覆盖。
