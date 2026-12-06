# 第三方组件与参考项目

DR Dict 以 GNU 通用公共许可证第 3 版（GPL-3.0-only，见 [LICENSE](LICENSE)）发布。下列组件与参考项目的权利归各自作者所有；分发编译产物时请保留它们的许可文本。

## 随程序构建或分发的依赖

C++ 依赖在 CMake 配置时按固定版本下载（见 `CMakeLists.txt`、`app/CMakeLists.txt`），不提交到仓库。

| 组件 | 版本 | 许可证 / 来源 | 用途 |
| --- | --- | --- | --- |
| nlohmann/json | 3.12.0 | MIT — https://github.com/nlohmann/json （© Niels Lohmann） | JSON 消息与设置 |
| miniz | 3.0.2 | MIT — https://github.com/richgel999/miniz （© Rich Geldreich 等） | zlib / gzip / dictzip 解压 |
| SQLite | 3.53.4 amalgamation | 公有领域 — https://www.sqlite.org/copyright.html | 词头索引、收藏与历史 |
| OpenCC | 1.4.2 | Apache-2.0 — https://github.com/BYVoid/OpenCC （© Carbo Kuo 及贡献者） | 简繁转换；配置与 `.ocd2` 词典随程序位于 `opencc/` |
| marisa-trie（OpenCC 内置） | 0.3.1 | BSD-2-Clause 或 LGPL-2.1-or-later — https://github.com/s-yata/marisa-trie | OpenCC 词典 |
| darts-clone（OpenCC 内置） | 0.32h | BSD-2-Clause — https://github.com/s-yata/darts-clone | OpenCC 词典 |
| RapidJSON（OpenCC 内置） | 1.1.0 | MIT — https://github.com/Tencent/rapidjson （© THL A29 Limited / Tencent 及 Milo Yip） | OpenCC 配置解析 |
| Microsoft.Web.WebView2 SDK | 1.0.2903.40 | Microsoft SDK 许可 — https://www.nuget.org/packages/Microsoft.Web.WebView2 | WebView2 宿主；运行时使用系统安装的 WebView2 Runtime，不重新打包 Chromium |

前端仅在构建时使用 [Vite](https://vite.dev/)（MIT）与 [TypeScript](https://www.typescriptlang.org/)（Apache-2.0），运行时不需要 Node.js。界面图标为本项目绘制；设置齿轮使用系统自带的 Segoe Fluent Icons 字体，不随程序分发。

## 参考项目与格式文档（未包含其代码）

- **GoldenDict-ng**（GPL-3.0）— https://github.com/xiaoyifang/goldendict-ng 。参考其 Ctrl+C+C 弹窗（`scanpopup.cc`、`winhotkeywrapper.cc`）、MDict `@@@LINK=` 跳转与资源查找（`mdx.cc`）、StarDict 读取（`stardict.cc`）、MediaWiki 查询（`mediawiki.cc`）、简繁转换（`chinese.cc`）、文本折叠（`Folding::apply`）与发音播放的行为，由本项目独立实现，源码中对应位置注明了出处。
- **writemdict** — https://github.com/zhansliu/writemdict 的 MDict 文件格式说明（`fileformat.md`）；StarDict 的 “StarDictFileFormat” 文档；LZO 发行版中的 `doc/LZO.TXT` 与 `lzo1x_d.ch` 格式说明。LZO1X 解压与 RIPEMD-128 为本项目按文档独立实现。
- **Notion 深色配色** — https://docs.super.so/notion-colors ，深色主题的配色参考。

## 在线服务（可在设置中关闭）

- **哔哩哔哩 Index-Translate** — https://github.com/bilibili/Index-Translate 。默认在线翻译使用其免费公开接口 `index-translate.bilibili.com`，请求格式按其 `inference/llm/call_api.py` 实现；不包含模型文件，使用须遵守该项目及接口的条款。
- **小牛翻译开放平台** — https://niutrans.com 。可选的翻译服务，使用用户自己的 App ID / API Key，须遵守其服务协议。
- **维基词典（Wiktionary）** — https://www.wiktionary.org/ 。可选的在线释义，内容按 CC BY-SA 4.0 授权，显示时附带出处与许可链接。
- **Codex、Claude Code、opencode** — AI 助查调用用户本机已安装并登录的命令行工具，不随程序分发；使用须遵守各自服务条款。

## 同作者项目

- **DR Reader** — https://github.com/yldm-ai/dr-reader ：`ui/` 原生窗口外壳、AI 问书面板与设置页的实现沿用自 DR Reader。
- **DR Music** — https://github.com/yldm-ai/dr-music ：`app/src/http.h` 的 WinHTTP 客户端改编自 DR Music。
- **MSIME-Windows**（水杉输入法）：标题栏命中测试、uiAccess 置顶经验、`scripts/convert-png-to-ico.ps1` 与 `scripts/install-uiaccess.ps1` 的签名流程参考或移植自该项目。

Windows、Win32、Direct2D、DirectWrite、DWM 与系统语音等组件属于 Microsoft。
