# 欢乐斗地主风格资源覆盖示例包（`happy_doudizhu`）

本目录是配合协议 v2 动态资源覆盖机制制作的示例资源包，用于覆盖客户端默认的快捷短消息词库与向量绘制扑克牌面/牌背。

## 包含内容

- [`messages.txt`](messages.txt)：16 条模仿《欢乐斗地主》经典快捷语与热门梗的预设短消息（例如 `快点吧，我等到花儿都谢了！`、`十七张牌，十七张牌你能秒我？！`、`给阿姨倒一杯卡布奇诺！` 等）。
- `cards/0.png` ～ `cards/53.png`：完整 54 张正式扑克牌面（按 `include/ddz_protocol.h` 约定：`0..12` 梅花 3–2、`13..25` 方片 3–2、`26..38` 红桃 3–2、`39..51` 黑桃 3–2、`52` 小王、`53` 大王），规格为 `250×350` 不透明 RGB PNG。
- `cards/back.png`：经典红色花纹扑克牌背（`250×350` RGB PNG）。

## 使用方式

### 1. 独立服务端命令行加载

```bat
build\release\ddz_server.exe --res-dir res_packs\happy_doudizhu --res-policy required
```

- `--res-policy required`：强制所有加入房间的客户端在入座前同步本资源包。
- `--res-policy optional`：允许客户端可选同步，未下载或跳过时回落客户端内置默认资源。

### 2. GUI 客户端房主加载

1. 启动 `build\release\ddz_client.exe`。
2. 进入「局域网开房」页面，点击资源目录旁的「选择」按钮，选中本仓库下的 `res_packs\happy_doudizhu` 目录。
3. 设置合适的资源策略并开启房间，其他玩家加入时即可自动同步短消息与扑克牌面/牌背。

## 美术资源版权声明

本资源包中的 54 张扑克牌面与牌背图片素材来自公开领域 / CC0 开源项目：

- 来源仓库：`AustinGabriel/Public-Domain-and-CC0-Playing-Cards`
- 授权协议：CC0 1.0 Universal（Public Domain），详见同目录下的 [LICENSE-CC0.txt](LICENSE-CC0.txt)。
- 为适配 EasyX 的 `StretchBlt` 渲染路径并控制传输体积，原始透明圆角素材已统一合成纯白底色并等比缩放至 `250×350`。
