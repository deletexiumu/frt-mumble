<p align="center"><img src="themes/Default/mumble.png" width="160" alt="联盟标志"></p>

<h1 align="center">frtble</h1>

<p align="center">联盟专用的语音客户端，基于 Mumble，支持 macOS 和 Windows。</p>

<p align="center">中文 · <a href="README.en.md">English</a> · <a href="README.ja.md">日本語</a> · <a href="README.ru.md">Русский</a> · <a href="README.es.md">Español</a> · <a href="README.fr.md">Français</a> · <a href="README.ko.md">한국어</a></p>

![主界面](screenshots/main-zh.png)

frtble 是从 [Mumble 官方仓库](https://github.com/mumble-voip/mumble) fork 而来的定制版，针对联盟日常开团的用法做了改进。它可以直接连接原版 Mumble 服务器，和使用原版客户端的人正常通话。

## 下载安装

到 [Releases](https://github.com/deletexiumu/frt-mumble/releases/latest) 下载最新版。

| 系统 | 文件 | 要求 |
| --- | --- | --- |
| macOS | `frtble-<版本>.dmg` | Apple 芯片，macOS 15 或更新 |
| Windows | `frtble-<版本>-x64.exe` | 64 位 Windows 10 或 11 |

- **macOS**：打开 dmg，把 frtble 拖进“应用程序”。安装包没有经过 Apple 公证，第一次打开被拦下时，到“系统设置 > 隐私与安全性”点“仍要打开”。
- **Windows**：运行安装程序。安装包没有商业签名，SmartScreen 提示时点“更多信息 > 仍要运行”。它和原版 Mumble 分开安装，互不覆盖。

原版 Mumble 里的服务器收藏、证书和设置会直接沿用。装好以后，新版本会在后台下载，退出 frtble 时自动安装。

## 和原版 Mumble 的区别

### 频道和消息

- **一眼看清自己在哪**：频道列表上方常驻一栏，写着当前所在和正在监听的频道，列表里也有“当前”“监听”标记。
- **频道不再自己展开**：默认只展开与你有关的频道，手动展开或收起的状态按服务器记住。
- **常用频道一键进入**：可以收藏频道，菜单里也会列出经常进入和监听的频道。
- **公告不会被刷走**：服务器公告固定在消息区上方；与你无关的进出记录默认收起，需要时切到“全部动态”查看。
- 搜索结果能区分同名频道。

### 语音和降噪

- 默认使用 RNNoise 降噪，处理速度约为原来的 4 倍，并限制了最大衰减，避免把人声一起压掉。
- 新增 DeepFilterNet3 降噪，适合环境噪声大的情况。

### 实时翻译

- 边听边翻译别人说的话，译文对应到具体的说话人。
- 按住按钮说中文，可以得到其他语言的文字和语音。
- 内置 EVE 术语对照表。支持 Gemini、OpenAI、Grok、通义和自建服务，需要自己的 API Key。详见[使用说明](docs/LiveTranslation.md)（英文）。

### 游戏内界面

- macOS 重新支持游戏内界面，会显示在窗口模式或无边框窗口模式的游戏上方。
- 在游戏里就能移动界面和调整大小：把鼠标停在界面上，旁边会出现按钮，拖动中间的可以移动，点击 + 和 − 可以放大和缩小。点击界面的其他地方仍然传给游戏。Windows 的独占全屏模式下不能这样拖动。
- 时钟和帧率可以分别开关，各有自己的字体和颜色。勾选后显示在用户列表上方，和列表作为一个整体移动。
- macOS 也能显示游戏的帧率，需要授予“屏幕录制”权限。

### 额外修复的问题

下面这些问题在原版里存在，这里已经修好。

| 系统 | 问题 |
| --- | --- |
| 全部 | 有人离开频道或掉线时，如果正好收到这个人的语音，客户端可能崩溃 |
| 全部 | 断开连接的瞬间，音频线程仍在使用已删除的用户信息，可能崩溃 |
| 全部 | 手动收起的频道会因为列表滚动而自己展开 |
| 全部 | 消息区大小变化后不再跟随最新消息 |
| Windows | 拔掉耳机再插回去后一直没有声音，要重启才能恢复 |
| Windows | 游戏内界面的排除列表改了不生效 |
| macOS | 插拔或切换声音设备后可能崩溃或没有声音；选定的设备不在时不会改用默认设备 |
| macOS | 授予“辅助功能”权限后，按键发言等快捷键要重启才能用 |
| macOS | 开着中文输入法启动时，快捷键显示成编码，看不出是哪个键 |
| macOS | 主窗口在副屏时，连接窗口出现在另一块屏幕上，看起来像卡死 |
| 高分屏 | 游戏内界面的设置预览显示不完整、位置对不上 |

### 性能

2026 年 12 月实测，两个版本使用相同的设置，连接同一个测试服务器（200 个频道、100 个用户）。Mac 是 Apple M4 Pro，Windows 是 Ryzen 9 9955HX3D 和 Windows 11。

| 项目 | Mac 改进前 | Mac 改进后 | Windows 改进前 | Windows 改进后 |
| --- | --- | --- | --- | --- |
| 连着服务器但不说话时的 CPU（单核占比） | 22% | 1.2% | 4.9% | 0.2% |
| 内存 | 69 MB | 73 MB | 45 MB | 51 MB |
| 启动到可用 | 1.6 秒 | 1.2 秒 | 1.0 秒 | 1.0 秒 |
| RNNoise 处理一帧（10 毫秒语音） | 470 微秒 | 107 微秒 | 354 微秒 | 78 微秒 |

### 更新

- 自带版本检查和自动更新，更新包经过签名校验。可以在“设置 > 网络”里关闭。

### 去掉的部分

- 只保留 macOS 和 Windows 客户端。服务端和 Linux 版请使用[原版 Mumble](https://github.com/mumble-voip/mumble)。
- 去掉了 Speex 降噪选项，旧设置会自动改用 RNNoise。

## 从源码编译

见[编译说明](docs/dev/build-instructions/README.md)。发布流程见[更新与发布](docs/dev/updates.md)。

## 来源和许可证

frtble 基于 [Mumble](https://www.mumble.info/) 1.7 开发，感谢 [Mumble 的所有贡献者](https://github.com/mumble-voip/mumble/graphs/contributors)。

本项目沿用原版的 BSD 许可证，版权归 The Mumble Developers 及各贡献者所有，全文见 [LICENSE](LICENSE)。联盟标志不在该许可证范围内。
