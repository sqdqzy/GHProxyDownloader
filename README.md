# GitHub 加速下载器（Windows C 版 + Android Material 3 版）

内置 34 个 GitHub 加速镜像（另加 **GitHub 直连**，共 35 条线路）。输入 GitHub 链接后自动解析、**自动并发测速（含直连）并自动选择最快线路**，多线程分段下载，支持断点续传、下载历史、打开/分享文件与失败重试。

> 设计原则：不提供"手动选镜像"的下拉框。测速会把 GitHub 直链和 34 个加速站点一起测，自动挑最快的可用线路。

---

## 一、目录结构

```
windows/                     Windows C 版（Win32 + WinHTTP，纯 C17）
  src/common.h               公共结构、35 条路由声明、DPI 缩放
  src/core.c                 链接解析、路由/镜像 URL 构建、格式化等
  src/http.c                 测速（35 路并发）、探测 Range、分段多线程续传下载
  src/main.c                 Win32 界面（自动测速→自动选线→自动下载/重试续传）
  src/cli.c                  Windows 命令行模式（-o / -d / -t / -m 等参数，自动测速选最快）
  res/                       图标、清单、资源脚本
  build/                     构建中间产物
  dist/GHProxyDownloader.exe 可直接运行的成品（Release，约 210 KB，静态链接，同时支持 GUI 与命令行）
  tests/cli_test.c           核心逻辑 CLI 测试
  tests/e2e_runner.py        GUI 端到端自动化测试（ctypes 驱动真实窗口）
  tests/cli_e2e.py           命令行模式端到端自动化测试
  screenshots/               端到端测试过程截图

android/                     Android Material 3 版（Kotlin + Jetpack Compose）
  app/src/main/java/com/ghproxy/downloader/
    MainActivity.kt          入口，接收 ACTION_SEND / ACTION_VIEW 分享进来的链接
    AppViewModel.kt          状态机：自动测速→自动选线→自动下载/重试续传、历史
    core/Mirrors.kt          35 条路由（34 镜像 + 直连）
    core/LinkParser.kt       与 C 版同规则的链接解析/规范化/文件名推导
    core/SpeedTester.kt      35 路并发测速（协程 + 信号量，512 KB Range 采样）
    core/DownloadEngine.kt   多线程分段下载、.ghdl.part/.ghdl.meta 断点续传
    core/Format.kt           大小/速度/时间/百分比格式化
    data/HistoryStore.kt     TSV 历史（与 Windows 版同格式 GHASPART-HISTORY-1）
    ui/Theme.kt              Material 3 明/暗主题
    ui/HomeScreen.kt         主界面：链接卡片、状态卡片、线路测速/下载历史两页签
  app/src/test/...           单元测试（解析、分段、meta、历史、真实网络测速+续传）
  dist/GHProxyDownloader-debug.apk   Debug 签名 APK（约 16 MB）
  screenshots/               模拟器验证截图（如有）
  gradle-run.sh              精简环境启动本地 Gradle 8.13 的脚本
```

---

## 二、功能清单（两端一致）

| 功能 | 说明 |
| --- | --- |
| 自动解析 | 支持 github.com 仓库/Release/Archive/Raw/Gist、raw.githubusercontent.com、codeload.github.com、简写 `owner/repo`；已带镜像前缀的链接自动剥离（最多 4 层嵌套）后再规范化 |
| 测速选线 | 链接解析成功后立即自动测速：**GitHub 直连 + 34 个镜像 = 35 条线路**并发采样（每路 512 KB Range），按速度降序排列，自动选中第一名并高亮；失败线路给出原因（域名解析失败 / 连接超时 / 读取超时 / 证书校验失败 / HTTP 429 等） |
| 下载 | 默认 8 线程（可调 1–16），先探测目标是否支持 Range：支持则按每段 ≥256 KB、最多 32 段切分并发下载；不支持则单流下载 |
| 断点续传 | 下载中写入 `<文件名>.ghdl.part` 和 `<文件名>.ghdl.meta`（分段进度，原子替换）；取消/失败/被杀进程后保留，重试时从已有进度继续；完成后改名为正式文件并清理临时文件 |
| 一键下载 | 未测速时点"下载"会先自动测速，测完自动用最快线路开始下载 |
| 命令行（Windows） | 单行命令：`GHProxyDownloader.exe <GitHub链接> [-o 输出位置] [-d 输出目录] [-t 线程数] [-m 线路] [--no-history] [-q]`。省略 `-m` 或不指定加速站点时自动测速（含 GitHub 直连）并选最快站点下载；也可 `-m direct` 不用加速站点，或 `-m <域名/编号>` 指定站点；支持断点续传、进度与测速结果输出、退出码。详见下文"命令行模式" |
| 重试 | 历史里对未完成条点"重试下载"：若当前测速结果不是该链接的，会先为该链接自动测速（为续传选最快线路），完成后自动继续下载 |
| 下载历史 | TSV 持久化（`GHASPART-HISTORY-1`）：文件名、大小、线路、进度/百分比、状态（下载中/已完成/失败/已取消/已中断）、时间、线程数、错误信息；最新在前；可重试、打开、分享、复制链接、删除（未完成的会一并清理临时文件） |
| 打开 / 分享 | Windows：ShellExecute 打开、剪贴板 CF_HDROP 分享、复制原始链接；Android：ACTION_VIEW + FileProvider、ACTION_SEND 系统分享、ClipboardManager 复制链接 |
| 默认下载目录 | Android：`Android/data/com.ghproxy.downloader/files/download`；Windows：exe 同目录 `download\` |
| 界面 | Windows：Win32 自绘控件 + ListView，DPI 感知、深色/浅色跟随系统；Android：Material 3（Compose），动态明暗主题，Snackbar 提示 |

---

## 三、Windows C 版

### 构建（w64devkit，GCC 16.2.0）

```bash
export PATH="/d/DevTools/w64devkit/bin:$PATH"
cd windows
windres -I res res/app.rc -O coff -o build/app_res.o
gcc -std=c17 -O2 -Wall -Wextra -municode -mwindows \
    src/main.c src/cli.c src/core.c src/http.c build/app_res.o \
    -o build/GHProxyDownloader.exe \
    -lwinhttp -lcomctl32 -lshell32 -luser32 -lgdi32 -ladvapi32 -lole32 -lshlwapi -static -s
# CLI 核心测试
gcc -std=c17 -O2 -Wall -Wextra -municode tests/cli_test.c src/core.c src/http.c \
    -o build/core_tests.exe -lwinhttp -static
```

成品：`windows/dist/GHProxyDownloader.exe`（无外部 DLL 依赖，同一文件既是图形界面也是命令行程序）。运行时可识别系统环境变量 `HTTPS_PROXY` 走代理。

### 命令行模式

无参数直接运行打开图形界面；带参数运行时进入命令行模式（控制台/管道均输出 UTF-8 文本）：

```bat
:: 最简用法：不指定加速站点，自动对 GitHub 直连 + 34 个加速站点测速并选最快线路下载到 程序目录\download\
GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64

:: 指定输出文件（父目录不存在会自动创建）
GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-windows-amd64.exe -o D:\downloads\jq.exe

:: 指定输出目录、线程数
GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64 -d D:\downloads -t 16

:: 不使用任何加速站点（仅 GitHub 直连）
GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64 -m direct

:: 指定某个加速站点（跳过全量测速），输出到当前目录 jq
GHProxyDownloader.exe https://github.com/jqlang/jq/releases/download/jq-1.7.1/jq-linux-amd64 -m gh.monlor.com -o jq
```

| 参数 | 说明 |
| --- | --- |
| `<GitHub链接>` / `-u, --url` | GitHub 链接（位置参数，直接跟在程序后即可；支持 Release/Archive/Raw/Gist、`owner/repo` 简写及带镜像前缀的链接） |
| `-o, --output <文件或目录>` | 输出位置：已存在的目录或以 `\` 结尾视为目录（保存为 `目录\文件名`）；否则视为文件路径。父目录会自动创建 |
| `-d, --dir <目录>` | 输出目录（不存在会自动创建，文件名由链接解析得到） |
| `-t, --threads <1-16>` | 下载线程数（默认 8） |
| `-m, --mirror <线路>` | 线路：`auto`（默认，自动测速选最快）、`direct`（GitHub 直连，不使用加速站点）、站点域名（如 `gh.monlor.com`）或 `--list-routes` 中的编号（0–34）。指定具体线路时跳过全量测速 |
| `--no-history` | 不写入 `history.tsv` 下载历史（默认写入，与 GUI 共用同一历史文件） |
| `-q, --quiet` | 精简输出 |
| `--list-routes` | 列出 GitHub 直连与 34 个加速站点（编号、名称） |
| `--gui [GitHub链接]` | 打开图形界面（可选预填链接） |
| `-h, --help` / `-V, --version` | 帮助 / 版本 |

说明：

- 自动模式会对 35 条线路并发测速（10 路并发，每条采样目标文件前 512 KB Range，不含握手/首字节等待），按速度降序列出每条线路结果（成功显示速度与延迟，失败显示中文原因），随后自动用最快线路下载。
- 默认保存到程序所在目录的 `download\` 子目录；若程序目录不可写则回退到 `%LOCALAPPDATA%\GHProxyDownloader\download\`。
- 断点续传：下载过程写入 `<输出>.ghdl.part` / `<输出>.ghdl.meta`；按 Ctrl+C 取消、下载失败或进程被结束后再次运行同一命令，会检测到未完成进度并从断点继续，完成后自动改名并清理临时文件。
- 退出码：`0` 成功，`1` 运行错误，`2` 参数或链接错误，`3` 下载失败，`4` 无可用线路，`130` 已取消（Ctrl+C）。
- 由于主程序是图形子系统程序，在 `.bat` 批处理中调用时如需等待其结束，请使用 `start /wait GHProxyDownloader.exe ...`（PowerShell、Git Bash 或交互式 cmd 直接调用会自动等待）。
- 测速与下载均使用与 GUI 相同的引擎；`-m direct` 仅使用 GitHub 直连，不回退到加速站点。

### 已验证（GUI 端到端自动化 `windows/tests/e2e_runner.py`）

- PHASE1：粘贴链接 → 自动解析 → 自动测速 35 条 → 自动选中最快 `gh.monlor.com（0.53 MB/s）`，首行高亮；点下载 → "下载完成：jq-linux-amd64（2.2 MB）"；sha256 与官方一致；`history.tsv` 记录"已完成 · 100% · 线路 gh.monlor.com"；分享/复制链接剪贴板校验通过。
- PHASE2：再次下载约 120 ms 后取消 → 生成 `jq-linux-amd64 (1).ghdl.part/.meta`，历史记录"已取消 · 22%"。
- PHASE3：重启进程 → 历史页选中已取消记录 → 点"重试下载" → 先自动测速（文案提示"正在自动测速（为重试选择最快线路）"）→ 自动续传完成 → sha256 一致，临时文件清除。

截图见 `windows/screenshots/`：`p1_0_initial`、`p1_1_testing`、`p1_2_results`、`p1_4_done`、`p2_2_canceled`、`p3_0_history`、`p3_1_retry_testing`、`p3_2_retry_done`。加入命令行模式后已重跑该 GUI 回归，三阶段仍全部通过（同一 exe）。

### 已验证（命令行端到端自动化 `windows/tests/cli_e2e.py`，输出 `ALL CLI TESTS PASSED`，约 60 秒）

- 元信息与参数：`--version`（1.1.0）、`--help`、`--list-routes`（35 行：0–33 镜像 + 34 GitHub 直连）正常；未知参数、缺少链接、无效链接、线程越界（`-t 99`）、未知线路、`-o` 与 `-d` 冲突、缺少参数值、多余链接均返回退出码 2 并给出中文错误。
- 自动测速选最快 + `-o` 文件：`GHProxyDownloader.exe <jq 链接> -o ...\custom\deep\jq-auto.bin -t 8 --no-history` → 解析 → 35 路测速（当次 8 / 35 可用，结果表含“GitHub 直连”及各失败线路原因）→ “已自动选择最快线路 gh.monlor.com（0.80 MB/s）” → 下载完成，2,319,424 字节，sha256 `5942c9b0…19c8ff5` 一致；父目录自动创建，无 `.ghdl.*` 残留（约 18 秒）。
- 指定线路：`-m gh.monlor.com -d <目录> -q` 跳过测速，保存为 `目录\jq-linux-amd64` 并校验 sha256；`--mirror=gh.monlor.com --output=<文件>` 输出“已指定线路：gh.monlor.com（跳过测速）”且不进行全量测速。
- 不使用加速站点：`-m direct` 输出“已指定线路：GitHub 直连（跳过测速）”，不回退到镜像；本次测试时本机直连 GitHub 返回 HTTP 504，程序按约定以退出码 3 干净失败并打印错误（直连下载逻辑与 GUI 直连线路相同）。
- 断点续传：指定线路下载中，在 `.ghdl.meta` 记录进度 706,103 字节时强杀进程，`.ghdl.part`（预分配 2,319,424）与 `.ghdl.meta`（282 字节）保留；重新运行同一命令提示“检测到未完成的下载进度，将从断点继续（断点续传）”，2.6 秒完成，sha256 一致，临时文件清除。
- 默认目录 + 历史：把 exe 复制到独立目录后运行无选项单行命令 `<exe> <链接> -t 8` → 自动测速选最快并下载到 `程序目录\download\jq-linux-amd64`（sha256 一致），同目录生成 `history.tsv`，包含已完成记录（状态 `1`、线路、大小/已下载 2319424、8 线程），并提示“已记录到下载历史”。所有临时测试目录已清理。

---

## 四、Android Material 3 版

### 技术栈

Kotlin 2.1.0、Jetpack Compose（BOM 2025.02.00）+ Material 3、AGP 8.9.1、Gradle 8.13、JDK 21（temurin-21）、compileSdk 35 / minSdk 26 / targetSdk 35、JVM target 17。

### 构建

```bash
# 本地 Gradle 8.13 + temurin-21（gradle-run.sh 用 env -i 规避 shell 环境变量过大导致 xargs 报错）
./gradle-run.sh :app:testDebugUnitTest --console=plain          # 单元测试
./gradle-run.sh :app:testDebugUnitTest -Dnet.tests=true --tests "com.ghproxy.downloader.core.NetworkEngineTest" --console=plain  # 真实网络测试
./gradle-run.sh :app:assembleDebug --console=plain              # 生成 APK
# 模拟器 UI 端到端测试（需要已连接的模拟器/设备，APK 位于 android/dist/）
python tests/emu_e2e.py
```

两个已踩过的坑（脚本/配置里已处理）：

1. **Don't 用本机 HTTP 代理跑 Gradle**：Windows 代理对 Java 的 `CONNECT` 返回 400，而 Java 直连 `dl.google.com` 正常（约 1.7 s）。`~/.gradle/gradle.properties` 里的 `systemProp.https.proxyHost` 必须去掉。
2. **工程路径含中文**：AGP 需要 `android.overridePathCheck=true`（已写入 `android/gradle.properties`）；但 Gradle 的测试工作进程在中文路径下会 `ClassNotFoundException`，因此构建/测试时把工程同步到纯 ASCII 目录（如 `C:\ghproxy_build`）执行，再把 APK 复制回 `android/dist/`。

### 已运行的测试

- 单元测试 38 项（`LinkParserTest` 23、`HistoryStoreTest` 4、`DownloadEngineTest` 9、`NetworkEngineTest` 2）：解析规则、文件名清洗、分段规划、meta 往返/损坏拒绝、历史路径冲突与孤立 partial 复用、TSV 转义、历史损坏降级等全部通过。
- 真实网络测试（`-Dnet.tests=true`）：
  - `speedTestIncludesDirectAnd34Mirrors`：实测 35 条线路，**7 条可用**（`gh.monlor.com` 0.74、`github.ednovas.xyz` 0.70、`fastgit.cc` 0.69、`github.boki.moe` 0.61、**`GitHub 直连` 0.52**、`gh.chjina.com` 0.44、`ghproxy.monkeyray.net` 0.42 MB/s），失败线路均带中文原因，可解析出文件总长 2,319,424 字节。
  - `downloadCancelsAndResumesThroughFastestRoute`：自动选中最快线路 `gh.monlor.com` → 写入 53,296 字节后取消 → `.part`（预分配 2,319,424 字节）与 `.meta` 保留且可解析出分段进度 → 再次 `execute()` 断点续传完成 → sha256 = `5942c9b0…19c8ff5` 与官方一致，临时文件已清理。

### 模拟器验证（`android/tests/emu_e2e.py`，Android 15 / API 35，1080×2400，Android 虚拟设备）

> 环境说明：本机 `C:\Android\system-images\android-36.1\...` 镜像不完整（缺 `system.img`），因此另装 `system-images;android-35;google_apis;x86_64` 并新建 AVD `ghproxy_api35` 验证；测试期间用 `adb emu network speed gsm/full` 给模拟器 NAT 限速，以便在 2.2 MB 文件下载途中稳定地"取消"。

测试脚本通过 adb 驱动真实界面（`uiautomator dump` 定位控件、`input tap` 点击、`screencap` 截图、`run-as` 读取应用历史文件、`sha256sum` 校验产物），最终输出 `E2E_OK`：

- **PHASE A（分享链接 → 自动解析 → 自动测速 → 自动选线 → 下载）**：通过 `ACTION_SEND` 把 jq Release 链接分享进应用 → 显示"已解析：jq-linux-amd64 · Release 文件 · jqlang/jq" → 自动测速 35 条（进度"正在自动测速… 30 / 35 条线路已完成"，列表首行 `GitHub 直连 0.55 MB/s`）→ 结果"测速完成：8 / 35 条线路可用，已自动选择最快线路 gh.monlor.com（0.77 MB/s）"（各次运行最快线路在 `gh.monlor.com` / `github.boki.moe` / `github.ednovas.xyz` / `gh.chjina.com` 间变化，直连稳定可用）→ 点"下载" → "下载完成：jq-linux-amd64（2.2 MB，用时 2.9 秒）"，历史卡片显示线路/100%/操作按钮，Snackbar 提示"下载完成：jq-linux-amd64"；`sha256sum` = `5942c9b0…19c8ff5`；`history.tsv` 第 1 行状态 `1`（COMPLETED）、线路、size/downloaded 均为 2319424。
- **PHASE B（取消 → 断点续传）**：再次点"下载"生成 `jq-linux-amd64 (1)`，限速状态下点"取消" → 状态"已取消，已保存进度；点击"重试下载"可继续（断点续传）"；目录保留 `jq-linux-amd64 (1).ghdl.part`（2319424 字节）与 `.ghdl.meta`（252 字节）；切到"下载历史"页签可见"已取消"卡片与"重试下载"按钮 → 点击后直接续传（内存中已有该链接测速结果，无需重测）→ "下载完成：jq-linux-amd64 (1)（2.2 MB，用时 2.4 秒）"，sha256 一致，临时文件已清理，历史两行均为已完成。
- **PHASE C（冷启动 → 重试 → 自动测速 → 续传）**：再制造一条已取消记录 → `am force-stop` 杀进程后重新打开（无测速结果、无链接输入）→ "下载历史"页签点"重试下载" → 状态变为"优选线路：正在自动测速…"（按钮变"取消测速"）→ 自动完成 35 条测速并用最快线路续传 → "下载完成：jq-linux-amd64 (2)（2.2 MB，用时 5.3 秒）"，sha256 一致，历史 3 行均已完成、无 `.ghdl.*` 残留、`logcat` 无 `AndroidRuntime` 崩溃。

图标列：`android/screenshots/`

| 文件 | 内容 |
| --- | --- |
| `a0_parsed_testing.png` | 自动测速进行中（30/35，列表含 GitHub 直连 0.55 MB/s），按钮为"取消测速" |
| `a1_results.png` | 测速完成，自动选中并高亮最快线路（"最快"徽标、蓝底卡片），下方为其余线路 |
| `a2_downloading.png` / `a3_done.png` | 下载完成状态卡片、历史卡片（打开/分享/复制链接/删除）与 Snackbar |
| `b0_canceled.png` | 取消后的状态与进度条（0% · 可断点续传） |
| `b1_history.png` | 下载历史页签：已取消记录（重试下载/复制链接/删除）与已完成记录 |
| `b3_retry_done.png` / `b4_history_done.png` | 同会话重试续传完成后的状态与全部已完成的历史 |
| `c0_cold_start.png` | 冷启动后的空状态链接页 |
| `c1_retry_testing.png` | 冷启动重试触发的自动测速（"优选线路：正在自动测速…"） |
| `c2_retry_done.png` / `c3_history_all_done.png` | 冷启动重试续传完成、历史 3 条全部已完成 |

> 已知限制：Debug 签名 APK 仅用于直接安装验证；若要发布到应用商店需自行配置 release 签名。首次安装后首次启动时若模拟器网络尚未就绪（`partialConnectivity`），测速会全部失败并提示"测速完成：GitHub 直连与 34 个镜像均不可用…"，稍后点"重新测速"即可。
