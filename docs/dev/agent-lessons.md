# 审查和清理的经验教训

这份文档记录对本仓库做安全审查、死代码清理时得出的经验，供以后的审查（人或 AI）参考。每一条都对应仓库历史里的具体 PR 或提交。

规则：

- 条目编号（L、V、S、A）只增不减，不重复使用。过时的条目用删除线划掉并写明原因，不要删掉。
- 第四节只记用户亲自确认过的取舍。审查时不要擅自撤销这些取舍，也不要悄悄扩大风险范围。
- 需要改 `.github/` 或需要用户在网页、本机上操作的事，记在“待人工处理”，不要混进清理 PR。

## 一、不该直接合并的 PR（L）

- **L1** PR 32（1.2.0，游戏内界面显示完整用户名）让 `OverlayGroup` 的外框随子项变化却没有调用 `prepareGeometryChange()`，用户离开后场景索引读到已释放的对象，macOS 上崩溃两次。1.2.0 发布不到两小时后由 PR 34（1.2.1）修复。改动游戏内界面里图形项的尺寸或增删逻辑时，先补“用户离开、名字变短”的测试（PR 34 在 `TestOverlayUserGroup` 里补了 `usersCanLeaveAfterTheirBoxBecameNarrower`），再发版。
- **L2** PR 35 把 VC 运行库安装包缓存到 Windows 构建机，7 分钟后又合并了 PR 36：安装包一直附带 Visual Studio 2022 的运行库（14.44），而程序用 Visual Studio 2026（MSVC 19.51）编译，需要 14.51 以上。动到安装包附带的运行库时，要对比运行库版本和编译器版本（PR 36 加了这个构建检查）。
- **L3** PR 28 用 `pull_request_target` 触发自动合并，但公开仓库默认不允许这种触发，工作流启动即失败，由 PR 30 改成 `pull_request`。新的工作流触发方式，先在一个测试 PR 上确认能跑起来，再合并依赖它的改动。
- **L4** 游戏内界面拖动功能在约三小时里连续合并了 PR 19、20、23、24，分两次发版（1.0.3 和 1.0.5，中间的 1.0.4 是别的改动）。PR 23 才发现 EVE 在 macOS 上报告的进程号是 -1、每帧会送来两三次，测试用的假游戏程序没有这些特点。游戏内界面的改动，要在真实的 EVE 客户端上看过再发版（在用户的 Mac 上测试之前须先得到用户同意）。
- **L5** 分支命名规则先在 PR 16 写成下划线（`type_name_topic`），PR 26 又按用户的纠正改成斜杠。客户端名称也在 PR 11、PR 12 里改了两次。写进 `AGENTS.md` 的约定，格式以用户原话为准。

## 二、验证缺口（V）

- **V1** 云端容器编译不了客户端（PR 42 之前已去掉 Linux 支持），只在 Windows 上编译的代码只有 CI 会编译。PR 42 删掉一个头文件后，`GlobalShortcut_win.h` 失去了间接引入的 Windows 类型，Windows 构建失败（运行 52864500621，提交 437b1d1）。修改后的提交 099119e 补了 `#include "win.h"`；PR 42 里还有好几个文件补了 `<QtCore/QBuffer>`。删头文件时，把它原来顺带提供的类型显式 include 进来，用非 unity 构建检查（见 `AGENTS.md`），并先开草稿 PR，等两边 CI 都通过。
- **V2** clang-format 检查反复失败：PR 41 的运行 52782561043，PR 42 的运行 52865660413、52866177341、52866759829。CI 用 clang-format 10，其他版本格式不同。每次推送前用 10 版格式化改过的文件（例如在虚拟环境里 `pip install clang-format~=10.0`）。
- **V3** PR 42 去掉了发往 `usage-report.mumble.info` 的使用统计，但崩溃报告仍会发往 `crash-report.mumble.info`，直到第 1 轮清理才去掉。每轮审查都列一遍客户端代码里写死的外部地址，逐个确认用途：

  ```
  grep -rnoE '"[^"]*(https?|wss?)://[^"/:]+' src --include=*.cpp --include=*.h --include=*.mm | grep -v '^src/tests/'
  grep -rn 'mumble\.info' src --include=*.cpp --include=*.h --include=*.mm | grep -v 'LICENSE>' | grep -v '^src/tests/'
  ```

  第 1 轮的结果见第五节。
- **V4** PR 40 里 Windows 部分的修复（WASAPI、HID 按键、快捷键）只经过 CI 编译，没有在 Windows 电脑上实际运行过。这类改动要在 PR 说明里写明“未在真机上测试”，并请用户在 Windows 上试用。
- **V5** PR 38 发现设置文件里的每包帧数读入时没有检查，过大的值会让原版 1.5 客户端听不到这个用户的声音。新增或改动设置项时，在读入时就限制取值范围。
- **V6** DeepFilterNet3 的 `Cargo.lock`（提交 8ed58d3，2026-12-28）锁定了很新的版本，例如 2026-12-27 才发布的 `flate2` 1.2.0。审查 Rust 依赖时：
  - 用 `cargo tree --locked --target all -i <crate>` 确认某个依赖是否真的会编译。锁文件里也有只在可选功能下才用到的包（例如 `sirocco`、`adler32furious`、`zlib-rs`，本仓库都不会编译）。
  - 对照 [RustSec 漏洞库](https://github.com/rustsec/advisory-db) 检查锁定的版本。第 1 轮的结果见第五节。

## 三、技术债和死代码（S）

- **S1** 上游删功能后留下只有声明、没有定义也没人调用的函数。第 1 轮删掉了 `MainWindow::recheckTTS()` 和 `OverlayConfig` 里与安装程序证书有关的三个声明。
- **S2** 删一个功能时，与它相关的联网代码可能在别处还活着（V3 的崩溃报告就是这样）。删功能时顺带搜一遍 `mumble.info` 和该功能的网络请求。
- **S3** 超大文件：`src/mumble/MainWindow.cpp` 4845 行，`src/mumble/UserModel.cpp` 2244 行（第 1 轮统计）。拆分是几千行的纯移动，按 `AGENTS.md` 要先开 issue 讨论；容器又编译不了客户端，所以第 1 轮没拆，记在“待人工处理”。可以按领域拆，例如全局快捷键处理（`on_gs*`、`updateTarget` 等）、用户和频道右键菜单（`qmUser_aboutToShow`、`on_qaUser*`、`qmChannel_aboutToShow`、`on_qaChannel*`）、连接和断开（`serverConnected`、`serverDisconnected`）、各种对话框入口（`open*Dialog`）。注意 unity 构建要求同一目录里的文件级 `static` 名字互不重复。
- **S4** PR 42 缩短了一些界面文字，但只更新了简体中文翻译，其他语言的 `.ts` 还是旧文字。

## 四、用户确认过、有意接受的风险

- **A1** 自己的提交在用户自己的 Mac 和 Windows 电脑上跑 CI（自建 runner）；外部 fork 的 PR 只用 GitHub 的机器，并且外部贡献者的工作流都要人工批准后才运行（用户 2026-12-28 决定，PR 5）。fork PR 可以改工作流文件本身，所以批准前要看它有没有动 `.github/`。
- **A2** knowing（deletexiumu）从本仓库分支开的 PR 在必需检查通过后自动合并，用的是用户自己的细粒度令牌 `AUTOMERGE_TOKEN`（用户 2026-12-30 要求，PR 28、30）。
- **A3** 实时翻译会把语音发给用户自己选择并填了密钥的 AI 服务商（Gemini、OpenAI、Grok、通义千问或自定义地址），这是用户要的功能（`feat/live-translate`，PR 4）。

## 五、清理记录

### 2026-12-31 第 1 轮

- **审查范围**：从上游基线 445b97d 到 master e9cdcca 的全部 PR（PR 1 到 42），重点是 PR 42（删掉约四分之一代码）和本仓库新增的模块：更新（`src/mumble/updates/`）、实时翻译（`src/mumble/livetranslate/`）、游戏内界面、回音和爆音检测、听力保护，以及 `.github/workflows/`。
- **安全结论**：没有发现恶意代码、后门或可疑依赖。
  - PR 42 新增的代码是删功能后的收尾：格式重排、补 include、混音循环和 `AudioOutput::initializeMixer` 的改写、忽略插件消息等，没有新的联网或执行外部程序的代码；删掉的部分里没有安全检查。
  - 更新：清单用 ed25519 签名校验，带防回滚序号，下载文件校验 sha256，只接受 https，macOS 安装前还核对代码签名。
  - 实时翻译的本机网页：只监听 127.0.0.1，检查 Host 和 Origin，接口要令牌，有 CSP，页面拿不到 API 密钥。
  - 发现并修复一处数据外发：崩溃后会询问是否把崩溃信息（Windows 上是含进程内存的转储，可能有服务器密码、证书私钥、翻译 API 密钥；macOS 上是系统的崩溃报告）、Windows 的 dxdiag 信息和邮箱发给原版 Mumble 的 `crash-report.mumble.info`。本轮删掉了崩溃报告功能和记住邮箱的设置；转储文件仍像以前一样在下次启动时删掉。
  - 其余写死的外部地址：GitHub（更新、关于页链接）、各 AI 服务商的接口和申请密钥页面、`www.mumble.info`（关于页链接）、`publist.mumble.info`（只有展开连接窗口里的“公共服务器”或没有收藏服务器时才会请求公共服务器列表，原版行为）。
  - Rust 依赖：`time` 0.3.45（RUSTSEC-2026-0009，只影响 RFC 2822 解析）、`tract-nnef` 0.19.16（RUSTSEC-2026-0217，只影响加载外来 NNEF 模型，本仓库只加载内置模型）、`memmap2` 0.5.10（RUSTSEC-2026-0186，unsound），都碰不到可利用的路径；`anymap2`、`paste` 已无人维护。
- **死代码**：删掉 4 个从未定义的函数声明（S1）。
- **超大文件**：`MainWindow.cpp` 4845 行、`UserModel.cpp` 2244 行，未拆分（S3）。
- **新增条目**：L1–L5、V1–V6、S1–S4、A1–A3。

## 待人工处理

- **CI 第三方组件钉死版本**：`pr-checks.yml` 用的 `erclu/check-crlf@master` 跟随分支；`jidicula/clang-format-action@v4.18.0`，`pr-checks.yml`、`release.yml` 和 `build.yml` 第一个任务里的 `actions/checkout@v6`，`release.yml` 里的 `actions/download-artifact@v8`，`stale_issues.yml` 里的 `actions/stale@v10`，以及 `.github/actions/sign-binaries` 里的 `actions/upload-artifact@v4` 和 SignPath 动作跟随标签。`release.yml` 的发布任务持有更新签名密钥，建议都改成提交哈希（`build.yml` 的构建步骤大多已经这样做了）。
- **Windows 构建机下载的工具没有校验**：`.github/actions/install-dependencies/install_windows_static_x86_64.sh` 下载 WixSharp 压缩包时不校验 sha256，`nathan818fr/vcvars-bash` 克隆的是最新提交。这些在用户自己的 Windows 电脑上运行，建议钉死提交并校验哈希。
- **自建 runner 的动作缓存**：`cache_actions.sh` 把动作压缩包缓存在 runner 本机，以后的任务（包括发布）直接使用。凡是能在自建 runner 上跑任务的人都能改这些缓存，所以 A1 的“外部 PR 需人工批准”不能关。
- **更新的测试开关**：正式版也认 `MUMBLE_UPDATE_FEED_URL` 和 `MUMBLE_UPDATE_TEST_PUBLIC_KEY` 这两个环境变量，能把更新源和公钥换掉。要先能改用户的环境变量才能利用，等于已经控制了这台电脑，风险低；可以考虑只在测试构建里启用。
- **拆分超大文件**：见 S3，先开 issue。
- **公共服务器列表**：连接窗口仍会在展开“公共服务器”时向 `publist.mumble.info` 请求列表并探测列表里的服务器。联盟版是否保留，由用户决定。
