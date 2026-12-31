# Multivoid

[English](../../README.md) · [Русский](ru.md) · 简体中文 · [Português (Brasil)](pt-br.md) · [Español](es.md) · [Deutsch](de.md) · [Français](fr.md)

**Voices of the Void 的多人联机模组**。为单人游戏（Unreal Engine 4.27）提供即装即用的合作模式，不修改任何原版游戏文件。

[![Latest build](https://img.shields.io/github/v/release/VOTV-MP/Multivoid?include_prereleases&label=latest%20build&color=2ea44f&style=flat-square)](https://github.com/VOTV-MP/Multivoid/releases)&nbsp;&nbsp;
[![Discord](https://img.shields.io/badge/Discord-5865F2?style=flat-square&logo=discord&logoColor=white)](https://discord.gg/bA6tGBvGMN)&nbsp;&nbsp;
[![Support on Boosty](https://img.shields.io/badge/Support%20on%20Boosty-F15F2C?style=flat-square&logo=boosty&logoColor=white)](https://boosty.to/pelmentor)

Voices of the Void（VOTV）是一款单人游戏，玩家独自运营一座信号观测站。Multivoid 让你们可以一起运营：你用自己的存档创建游戏，朋友加入你的世界。目前处于 **alpha** 阶段：所有版本都是开发中的预发布版，适用于游戏版本 **0.9.0n**。

## 获取

Multivoid 免费，发布在两个地方：

- [**Thunderstore**](https://thunderstore.io/c/voices-of-the-void/p/Pelmentor/Multivoid/)（通过 r2modman 或 Thunderstore Mod Manager），或
- 本仓库的 [**Releases 页面**](https://github.com/VOTV-MP/Multivoid/releases)。

每个发布版本都由本仓库的公开 CI 构建，并注明构建时使用的提交（`source:`）以及 zip 包的 SHA-256。

## 安装

你需要 Voices of the Void 0.9.0n（[在 itch.io 免费获取](https://mrdrnose.itch.io/votv)），可在 Windows 上运行，或在 Linux 上通过 Proton 运行。

1. 通过 **r2modman** 安装（推荐：它会为你配置加载器），或手动安装。
2. **备份你的存档。**
3. 启动游戏。主菜单中会出现**加入游戏**（Join a game）按钮。

手动安装、更新、Linux（Proton）、问题排查与卸载：[docs/install.md](../install.md)。

## 游玩

- **创建游戏**：在主菜单打开**开始游戏**（Start game），选择一个存档，再点击**用这个存档创建多人游戏**（Host this game (multiplayer)）。想开一个新世界的话，请先通过“新游戏”建一个存档。你可以设置玩家上限（包括你自己）：2、4（默认）、8 或 16。
- **加入**：点击主菜单中的**加入游戏**（Join a game）打开**服务器浏览器**，选择一局游戏；也可以点**通过加入码加入**（Join by code），或点**通过 IP 加入**（Join by IP）并输入房主的 IP。
- **主服务器和中继**（Master server and relay）默认开启，因此服务器列表、加入码以及无需端口转发的加入方式都可以直接使用。这些功能由我们的服务器 `master.multivoid.dev` 和我们的中继（美国和欧洲各一台）提供。打开服务器浏览器时、创建游戏时，以及你从列表或通过加入码加入游戏时，Multivoid 会连接这台服务器；单纯启动游戏时不会连接。这台服务器：
  - 维护游戏列表，并帮你和房主建立连接；
  - 回应更新检查和鸣谢名单的请求。

  在“NAT 穿透 / 中继”模式的游戏中，两名玩家无法直接连接时，数据会经由其中一台中继传输。无需注册账号，也没有遥测。服务器和中继都会保留连接日志。服务器的日志包含：IP 地址、用于识别你所装模组的密钥、所创建游戏的名称，以及加入了哪局游戏。
- **列表会显示一局游戏的哪些信息**：游戏名称（如果房主没有另外填写，也没有隐藏自己的昵称，就是房主的昵称加上“'s game”）、存档名称、天数和模式、版本、玩家人数、房主写的简介，以及是否有密码、作弊或自定义内容。列表还会显示游戏中所有人的昵称和已玩时长，除非这局游戏有密码，或者房主关闭了**在列表中显示我游戏的玩家**（Settings > Multiplayer: Hosting > Show the players of my game in the list）。如果不想让自己的昵称出现在玩家列表、名字搜索和你所创建游戏的默认名称中，请关闭**在服务器列表中显示我的名字**（Settings > Multiplayer: Profile > Show my name in server lists）。从你下一次创建或加入的游戏起完全生效。
- **谁能得知 IP**：列表从不显示 IP。不过，对于使用端口转发的游戏，以及房主没有选择**仅中继（隐藏你的 IP）**（设置 > 多人游戏：连接 > 路由（ICE） > 仅中继（隐藏你的 IP）；Settings > Multiplayer: Connection > Route (ICE) > Relay only (hides your IP)）的“NAT 穿透 / 中继”模式的游戏，任何尝试加入的人都能得知房主的 IP。房主能看到直接连接的玩家的 IP。当你以“NAT 穿透 / 中继”模式创建游戏时，你的电脑会 ping 我们的每一台中继（美国、欧洲）以选择最近的那台，因此它们都能看到你的 IP。当你加入以“NAT 穿透 / 中继”模式创建的游戏时，该游戏使用的中继（位于美国或欧洲）能看到你的 IP，即使最终是直接连接。
- **如何关闭主服务器和中继**：设置 > 多人游戏：连接 > 主服务器和中继（Settings > Multiplayer: Connection > Master server and relay；点击游戏设置中的**多人游戏**按钮即可打开模组的设置）。关闭后，Multivoid 不会连接任何服务器，除非你设置了自己的主服务器，或者打开了模型目录（见下文）。“通过 IP 加入”仍然可用，在同一网络中或通过 Radmin 之类的 VPN LAN 都可以；取消勾选**显示在服务器列表中**后，仍可创建**端口转发（UDP）**方式的游戏。如果在游戏进行中关闭，要到这一局结束后才会生效。
- **端口**：**NAT 穿透 / 中继**（NAT traversal / relay）模式的游戏只需开启主服务器和中继，无需其他设置：服务器列表会帮你们建立连接，因此无需任何人转发端口。在**端口转发（UDP）**（Port forwarding (UDP)）模式的游戏中，朋友直接连接到房主的电脑：房主需要把一个 UDP 端口转发到这台电脑；如果大家在同一网络中游玩，则无需转发。模式在“设置 > 多人游戏：连接 > 连接类型”中选择。
- **不显示在服务器列表中**：创建游戏时取消勾选**显示在服务器列表中**（Show in the server browser），只有拿到你加入码的朋友才能找到这局游戏。为了让加入码可用，游戏仍会向我们的服务器登记它的 IP、名称（默认含有你的昵称，除非你在服务器列表中隐藏了它）、版本和玩家人数，但不包括谁在玩。关闭主服务器和中继时，不会向我们的服务器发送任何数据，也就没有加入码：请创建使用端口转发的游戏（同样取消勾选该项），朋友即可在同一网络中（或通过 Radmin 之类的 VPN LAN）使用“通过 IP 加入”进入游戏。
- 主菜单和暂停菜单里的**皮肤**（Skins）以图片形式列出所有皮肤。在**模型目录**（Model catalog）标签页里可以查找《半条命》（Half-Life）的玩家模型，下载后即可换上。使用模型目录时，模组会从 GitHub 读取数据，GitHub 能看到你的 IP 地址。**转换模型**（Convert a model）可以把你自己的 `.mdl` 文件做成皮肤。
- **F1** 在主菜单里打开服务器浏览器，在游戏世界里则打开作弊菜单，前提是先在**设置 > 多人游戏：合作规则**（Multiplayer: Co-op rules）里打开**作弊**（Cheats），它默认是关闭的。开了作弊之后，按 **Home** 可以开关自由相机。**T** 打开聊天，**F12** 保存截图。这些按键和语音按键都能在**设置 > 绑定**（Binds）里修改。语音聊天是内置的。
- 出问题了？打开**设置 > 多人游戏：帮助 > 报告错误**（Multiplayer: Help > Report a bug）：它会保存一个日志 zip 包，其中其他玩家的地址和你的用户文件夹已被替换为占位符。请在 GitHub 上提交 [issue](https://github.com/VOTV-MP/Multivoid/issues/new) 并附上该 zip 包。错误报告只在 GitHub 上受理。优质报告的提交者会列入致谢名单。

## 已实现的功能

- **看得见、听得到的玩家**：完整的角色模型与你的皮肤、动画、布娃娃效果、显示生命值、饥饿值和睡眠值的头顶名牌、文字聊天和 3D 语音聊天。
- **随时加入**：加入者会收到房主的整个世界，即使正处于事件、下载或驾驶过程中。
- **共享的同一个世界**：可以拾取、搬运和投掷的物理道具；垃圾与垃圾堆；生物与 NPC；世界事件与天气；门、灯、开关、密码键盘和终端；睡眠、伤害、食物；全地形车（ATV）。
- **一起处理信号**：天线、信号探测（ping）、捕获信号、下载、解码、播放器、硬盘与机架、笔记本电脑和信号数据库。
- **所有人使用相同的构建版本**：同一局游戏中的每位玩家都需要相同的 Multivoid 构建版本。版本不匹配的玩家在加入前会被告知原因；旧版本之间仍可继续一起游玩，绝不强制更新。

各系统的完成程度：[docs/status.md](../status.md)。

### 已知限制

- 客户端可以铺开和收起地毯、张贴和取下海报；墙壁和钉子目前仍只有房主可以放置、修理或拆除。
- 部分爆炸尚未同步。
- 16 人上限只用模拟玩家测试过；尚未进行过真实的 16 人游戏。
- Multivoid 仅支持游戏版本 0.9.0n。不支持 0.10 预览版。

## 语言

界面自带英语、俄语和中文，会跟着你在游戏里选的语言走。任何人都可以再添加一种语言，或者订正现有的翻译，不用会编程：[src/votv-coop/locale/README.md](../../src/votv-coop/locale/README.md)。

## 工作原理

Multivoid 是放在标准 UE4SS 模组文件夹中的一个 DLL。UE4SS 只负责加载它：该 DLL 不从 UE4SS 导入任何内容，并自带反射、钩子、网络和界面。它通过反射驱动游戏自身的类，因此无需修改游戏资源，也无需重新打包游戏文件。

世界、随机结果和生物均以房主为准；客户端只说明想做什么，由房主执行。网络上传输 14 条不保证送达的姿态与状态流、一条语音流，以及一条保证送达且按顺序到达的信道；该信道分为三个优先级通道，共承载 314 种消息类型。

更多内容：[docs/architecture.md](../architecture.md)（概览）、[docs/rules.md](../rules.md)（哪些设置由房主决定，哪些由你自己决定）和 [docs/code-map.md](../code-map.md)（各部分所在位置）。版本由*游戏版本 + 构建号*组成，在游戏中显示为 `Multivoid 0.9.0n b<N>`：[docs/release.md](../release.md)。

## 从源码构建

[BUILDING.md](../../BUILDING.md) 介绍了如何在本地构建（Visual Studio、vcpkg），以及如何不装本地工具链、用 GitHub Actions 从 fork 构建。[CONTRIBUTING.md](../../CONTRIBUTING.md) 是修改代码的规则手册。欢迎提交 pull request：如果你在 fork 中改进了 Multivoid，请发到这里，让所有玩家都能用上。

**Fork 还是 pull request**？如果你相信自己能做得更好，并且能长年累月地维护一个模组，那就 fork Multivoid。如果不能，请提交 pull request。它不必完美：我们会审阅，并在需要的地方继续完善。

## 路线图

我们的方向:
- **整个游戏一起玩。** 让每个生物、事件和设备对所有玩家都一样,让客户端玩家能像主持者一样建造基地,还有洞穴(目前合作模式下还不能进入)。
- **持续运行的服务器。** 游戏自己运行,屏幕前不需要有人:朋友来来去去,主持者不在时世界照常运转。
- **更大的服务器。** 超过现在的 16 人,并为主持者提供管理这么多人所需的工具。
- **Voices of the Void 0.10:** 等稳定版发布后再适配。在那之前,Multivoid 继续使用 0.9.0n。

## 关于本项目

我在 2023 年发现了 VOTV，玩了好几个星期，此后每年都会回来看看有什么新内容。每一局都是很棒的单人体验，后来我很想和别人一起体验它。

我从十岁起就在做模组：先是 GTA:SA 的小型地图项目，然后是带有自制玩法模式的 SA-MP 服务器、Minecraft 服务器，以及用 Cheat Engine 做的汇编级模组。SA-MP 和 MTA 这样的项目让我看到了如何为一款从未有过多人模式的游戏加入多人功能，Multivoid 遵循它们的原则。

我设计架构、把控开发方向、进行测试，并决定每次发布什么、何时发布。代码借助 AI 工具（Claude）、通过 MCP 使用的 IDA，以及读取游戏 Blueprint 字节码的工具编写。完整的代码提交历史是公开的。

— Pelmentor

### 致谢

所有以代码、报告或审阅改进过本模组的人，都列在 [docs/credits.md](../credits.md) 中，并注明了各自的贡献：

**代码**：[Ghezra](https://github.com/Ghezra) · [arigalit](https://github.com/arigalit) · [petmav](https://github.com/petmav) · [Shinobu2](https://github.com/Shinobu2) · [Wigard](https://github.com/wigarddev) · [Prys](https://github.com/prysthedev) · [rqwq](https://github.com/rqwq) · Tarangok · Marlore · [gust138](https://github.com/gust138) · [AwazonDotCom](https://github.com/AwazonDotCom) · [huoyan1231](https://github.com/huoyan1231) · [Slintchen](https://github.com/Slintchen) · [archhn0madd](https://github.com/archhn0madd) · hediiiqq · [ElvardFIC](https://github.com/ElvardFIC) 和 [AquaFishhh](https://github.com/AquaFishhh)

**审阅与设计**：Moddy（[Relay](https://github.com/modestimpala/Relay)）· SentientYeet

**社区**：Mkola（Discord、视频和短视频）· [wootguy](https://github.com/wootguy)（《半条命》玩家模型目录）

**感谢前人的工作**：
- [MTA:SA](https://github.com/multitheftauto/mtasa-blue)：Multivoid 的架构以它为蓝本（未复制任何 MTA 代码）。
- [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS)：加载器、开发工具，以及注明出处后移植的反射算法。
- VoidTogether：VOTV 的第一次多人联机尝试，在设计本项目时研究过它。未取用任何代码；如果使用了它的某个想法，代码中会注明出处。

## 法律声明

Multivoid 是一个仅使用钩子的模组：不包含任何 Voices of the Void 的代码或资源。代码采用 [MIT 许可证](../../LICENSE)。所有随附组件的许可证文本见 [THIRD-PARTY-NOTICES.md](../../THIRD-PARTY-NOTICES.md)，发布 zip 包内也附有。可选的初始皮肤 pak（`scientists.pak`）由社区用其他游戏的资源改制而成，不受 MIT 许可证覆盖。Multivoid 与 VOTV 的作者没有任何关联。
