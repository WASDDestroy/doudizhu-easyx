# 斗地主

> 还挺好玩的，后续持续维护！

大学作业向的 EasyX 联机斗地主服务端/客户端实现。

## 核心特征

- 服务端/协议：
  - 零 EasyX 依赖，方便集成单元测试
  - 纯文本行协议，可以用 `telnet` 手敲验证
- 客户端：`src/gui/` 提供完整的 EasyX 图形客户端：
  - 基于小组件和脚手架的前端开发体验
  - 主菜单 + 牌桌 + 出牌交互 + 音乐/音效
  - 局域网联机：
    - 支持用户头像和自定义昵称
    - 支持全局和阵营短消息
    - 再来一局
    - 自动房间查找
    - 使用客户端建立游戏房间
  - 统一现代的用户界面，提供符合直觉的流畅交互体验
  - 多样的显示器适配：
    - 支持市面大多数常见屏幕比例和分辨率
    - 完善的多显示器支持
    - 最高支持 144Hz 刷新率进行游戏，或同步屏幕刷新率
    > [!warning]
    > 注意：如果显示器刷新率较高，受限于 EasyX 仅使用 CPU 进行图形解算，设备发热量和耗电可能会有较明显的提升。
  - 支持资源包覆盖，自定义你的游戏客户端，支持音乐音效、短消息、牌背牌面、牌桌资源的覆盖
- 开发体验：
  - 对外接口是 C 风格的（`extern "C"`、无 STL），只有面向过程基础的开发成员也能直接调用
  - 自带 `AGENTS.MD` ，出现人工难以排查的故障时方便 Agent 快速介入

## 构建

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

### CLI 服务端

命令行参数：

| 参数 | 说明 |
| --- | --- |
| `--port <n>` | 监听端口，默认 9527 |
| `--bots <mask>` | bot 席位掩码 0..7，bit0/1/2 对应座位 0/1/2 |
| `--first <seat>` | 固定首个叫分座位 0..2，默认随机 |
| `--seed <n>` | 洗牌种子，0 = 用时间。固定 seed 可复现整局 |
| `--verbose` | 打印每一条收发的协议行 |

### GUI 客户端

客户端是窗口程序，没有命令行参数：服务器地址、端口、昵称以及音乐/音效音量都在界面里配置。

## 已知限制

- 协议是明文的文本协议，因此非常不适合公网暴露
- 服务端未针对高并发请求做针对性开发（一次只处理一个房间），如果需要部署到小型服务器上供若干个房间使用，则需要较大规模重构
- 美术资源较为粗糙原始
