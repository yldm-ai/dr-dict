# DR Dict

基于 C++20 与 WebView2 的 Windows 本地桌面词典（水杉词典）。导入自己的 MDict / StarDict 词典即可离线查词，支持多词典并列查询、简繁同查、在任意程序中按 Ctrl+C+C 弹窗查词，以及可选的在线翻译、维基词典和 AI 助查。功能与格式处理参考 [GoldenDict-ng](https://github.com/xiaoyifang/goldendict-ng)（独立实现）。

## 安装

需要 Windows 10/11 x64 和 [Microsoft Edge WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/)（Windows 11 已自带）。

通过 [Scoop](https://scoop.sh/) 安装：

```powershell
scoop bucket add yldm https://github.com/yldm-ai/scoop-bucket
scoop install yldm/dr-dict
```

或从 [Releases](https://github.com/yldm-ai/dr-dict/releases) 下载 `DR-Dict-<版本>-win-x64-portable.zip`，解压后运行 `dr-dict.exe`。请保持 `web/`、`opencc/` 与程序在同一目录。

## 快速上手

1. **添加词典**：打开“设置 → 词典库”，选择 `.mdx` / `.ifo` 文件，或直接选择整个文件夹（递归查找）。词典留在原位，DR Dict 只建立索引。
2. **查词**：在搜索框输入，下方出现词头联想；回车或点选后，所有启用的词典结果并列显示，右侧目录可跳到某部词典。
3. **在其他程序中查词**：选中文字，按住 Ctrl 快速按两次 C，鼠标旁会弹出置顶的小窗口显示释义。需要 DR Dict 保持运行；关闭主窗口时它会最小化到托盘，从托盘菜单选“退出”才会真正退出。
4. **收藏与历史**：顶栏星标（Ctrl+D）收藏当前词，侧栏可切换“最近查询 / 收藏”。

### 常用操作

| 操作 | 方式 |
| --- | --- |
| 弹窗查词 | 在任意程序中选中文字，按 Ctrl+C+C |
| 收藏 / 取消收藏 | Ctrl+D |
| 打开 AI 助查面板 | Ctrl+J（需先在设置中开启） |
| 页面缩放 | Ctrl+滚轮、Ctrl + / Ctrl −，Ctrl+0 还原 |
| 继续查正文中的词 | 双击该词；或选中后右键“查询” |
| 前进 / 后退 | 顶栏箭头 |
| 关闭弹窗 | Esc、点击别处或鼠标移开（未固定时） |

### 功能

- **词典格式**：MDict（`.mdx`，自动带上 `.mdd`、`.1.mdd`、`.2.mdd`… 资源卷）与 StarDict（`.ifo/.idx[.gz]/.dict[.dz]/.syn`）。
- **查询**：词头联想（前缀，大小写 / 变音符 / 标点不敏感）、多词典并列查询、英文屈折形式回退（studies → study）；搜索框右侧的词典选择器可以只查某几本词典；最近查询可以逐条删除。
- **词条渲染**：每部词典的正文在独立 iframe 中渲染，词典自带的 CSS / JS / 图片 / 字体从 `.mdd` 或词典目录读取，样式互不干扰；`entry://`、`bword://` 跳转查询，`sound://` 播放发音，外部链接用系统浏览器打开；选中文字后右键可查询、复制、朗读或“问 AI”。
- **中文简繁同查**（OpenCC，可选）：查中文时同时查简体与繁体，繁体可选 OpenCC 标准、台湾正体、台湾正体及台湾用词、香港繁体或全部。每部词典标题右侧的“原 / 简 / 繁”切换该词典释义的写法，选择按词典记住。
- **词典库管理**：启用 / 停用、拖放排序、批量操作、简介、重建索引；移除的词典进入可恢复的“已移除”分组；刷新会重扫已添加的文件夹；文件丢失或变化时提示。
- **弹窗查词**：窗口可拖动、调整大小（大小会被记住）、固定、前进 / 后退，也可转到主窗口继续查；第一次 Ctrl+C 照常复制。可在“设置 → 词条”中关闭。
- **在线翻译**：长句和词典里没有的词默认由哔哩哔哩 Index-Translate 做中英互译，无需 API Key；“设置 → 在线”可选 2B、9B、35B-A3B 模型，也可改用小牛翻译（填写自己的 App ID / API Key）。可关闭自动翻译。
- **维基词典**（可选）：在“设置 → 在线”勾选 English Wiktionary 或中文维基词典后，查单词时其释义显示在本地词典之后，只保留英语、汉语等相关语言的部分。
- **AI 助查**（默认关闭）：在“设置 → AI 助查”开启，复用本机已安装并登录的 Codex、Claude Code 或 opencode，可选择模型和思考强度。回答流式显示，支持停止、复制和新对话；面板可用图钉固定在右侧。对话仅保留在当前窗口内存中。
- **外观**：跟随系统、浅色、深色，以及纸张、豆绿、雾灰、夜蓝、暖褐五套内置配色（深色下可反色显示词条）；可自定义背景颜色、主题色和背景图片（浓度、模糊可调）；Mica 或 Direct2D 标题栏；可调正文宽度。
- **发音**：音量默认 22%，可在设置中调节，录音和朗读都适用。

暂不支持：MDict 3.0、需要注册码的加密 MDict（Encrypted=1）、DSL / BGL / XDXF 等其他格式、全文搜索、`.spx` 发音。

### 隐私与联网

本地查词完全离线。只有以下功能会联网，且都可以在设置中关闭：在线翻译（原文发送给 index-translate.bilibili.com 或 api.niutrans.com）、维基词典（查询的词发送给 wiktionary.org，内容按 CC BY-SA 4.0 授权）、AI 助查（当前词语、选中文字和对话发送给你的 CLI 所连接的模型服务）。小牛翻译的密钥只保存在本机。

### 命令行

```text
dr-dict.exe [--data-dir <目录>] [--shell mica|direct2d] [--lookup <词> [--caret l,t,r,b] [--keyboard]] [词典文件或文件夹...]
```

- `--lookup <词>`：在鼠标旁的弹窗中查词；若 DR Dict 已在运行，就交给已运行的实例处理。[DR Reader](https://github.com/yldm-ai/dr-reader) 选词菜单中的“查词典”就是这样调用的。
- `--caret l,t,r,b`：文字光标所在行的屏幕矩形，弹窗开在它下方（放不下时在上方）；`--keyboard` 表示由按键唤起，弹窗不随鼠标移开而关闭。水杉输入法的查词快捷键使用这两项。
- 其他程序还可以通过 `WM_COPYDATA` 请求弹窗查词、取简短释义或让弹窗停靠在输入法候选窗旁，协议见 [docs/architecture.md](docs/architecture.md)。

默认数据目录为 `%LOCALAPPDATA%\DRDict`。

### uiAccess 版本（真正置顶）

普通构建中，弹窗使用常规置顶，能够盖住普通窗口。若要让它也盖住以管理员身份运行的程序、开始菜单和任务栏，需要 `uiAccess=true`。Windows 只认可使用受信任证书签名、并安装在 Program Files 中的 uiAccess 程序，所以默认构建不开启这一选项（CMake 选项 `DR_DICT_UIACCESS`）。

在管理员 PowerShell 中运行下面的命令，脚本会构建 uiAccess 版本、生成本机测试证书并加入信任、安装到 `C:\Program Files\DR Dict`、签名并创建开始菜单快捷方式：

```powershell
pwsh -File .\scripts\install-uiaccess.ps1
```

测试证书只能用于本机，不要对外分发用它签名的程序。

## 从源码构建

需要 Visual Studio 2026（C++ 桌面开发）、CMake ≥ 3.25、Node.js ≥ 22.18、pnpm、Python 3（构建 OpenCC 词典数据时使用），以及 WebView2 Runtime。C++ 依赖由 CMake 下载固定版本，首次配置需要联网。

```powershell
./scripts/build.ps1        # 安装前端依赖、配置、编译、运行测试
./scripts/build.ps1 -Run   # 同上并启动
```

产物位于 `build/bin/Release/`：`dr-dict.exe`（需与同目录的 `web/`、`opencc/` 一起分发）、`dr-engine-tests.exe`、`dr-dict-cli.exe`。

目录结构：

- `engine/` 词典格式（`mdict.cpp`、`stardict.cpp`）、解压（zlib / gzip / dictzip / LZO1X）、RIPEMD-128、文本折叠、SQLite 索引与词典库（`library.cpp`）。
- `ui/` 原生窗口外壳（沿用 DR Reader）。
- `app/` WebView2 宿主、消息桥、`https://dict.dr-dict.local/` 资源服务。
- `web/` Vite + TypeScript 界面；`web/public/frame.js|css` 注入每个词条 iframe。
- `tests/` 引擎测试（生成合成的 MDX / MDD / StarDict 文件）；`tools/dict_cli.cpp` 用真实词典做验证。

详见 [docs/architecture.md](docs/architecture.md)。

## 致谢

DR Dict 使用或参考了以下项目，感谢它们的作者与贡献者：

- [GoldenDict-ng](https://github.com/xiaoyifang/goldendict-ng)（GPL-3.0）：Ctrl+C+C 弹窗、MDict 链接与资源、MediaWiki 查询、简繁转换、文本折叠等行为的参考，独立实现。
- [OpenCC](https://github.com/BYVoid/OpenCC)（Apache-2.0）：简繁转换，及其内置的 marisa-trie、darts-clone、RapidJSON。
- [SQLite](https://www.sqlite.org/)（公有领域）、[nlohmann/json](https://github.com/nlohmann/json)（MIT）、[miniz](https://github.com/richgel999/miniz)（MIT）、[Microsoft WebView2 SDK](https://www.nuget.org/packages/Microsoft.Web.WebView2)。
- [writemdict](https://github.com/zhansliu/writemdict) 的 MDict 格式说明、StarDict 格式文档与 LZO 发行版的格式文档。
- [哔哩哔哩 Index-Translate](https://github.com/bilibili/Index-Translate)、[小牛翻译](https://niutrans.com)、[维基词典](https://www.wiktionary.org/)（内容 CC BY-SA 4.0）。
- [Vite](https://vite.dev/) 与 [TypeScript](https://www.typescriptlang.org/)（构建工具）。
- DR Reader、DR Music 与 MSIME-Windows（同作者项目）：窗口外壳、AI 面板、HTTP 客户端与图标 / 签名脚本。

完整说明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## 许可证

本项目以 [GNU 通用公共许可证第 3 版（GPL-3.0-only）](LICENSE) 发布。
