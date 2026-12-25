# Multivoid

[English](../../README.md) · [Русский](ru.md) · 简体中文 · [Português (Brasil)](pt-br.md) · [Español](es.md) · [Deutsch](de.md) · [Français](fr.md)

**Voices of the Void 的多人联机模组。** 为单人游戏(Unreal Engine 4.27)提供即装即用的合作模式,不修改任何原版游戏文件。

[![Latest build](https://img.shields.io/github/v/release/VOTV-MP/Multivoid?include_prereleases&label=latest%20build&color=2ea44f&style=flat-square)](https://github.com/VOTV-MP/Multivoid/releases)&nbsp;&nbsp;
[![Discord](https://img.shields.io/badge/Discord-5865F2?style=flat-square&logo=discord&logoColor=white)](https://discord.gg/bA6tGBvGMN)&nbsp;&nbsp;
[![Support on Boosty](https://img.shields.io/badge/Support%20on%20Boosty-F15F2C?style=flat-square&logo=boosty&logoColor=white)](https://boosty.to/pelmentor)

Voices of the Void(VOTV)是一款单人游戏,玩家独自运营一座信号观测站。Multivoid 让你们可以一起运营:你来主持自己的存档,朋友加入你的世界。目前处于 **alpha** 阶段:构建版本均为面向游戏版本 **0.9.0n** 的开发预发布版。

## 获取

Multivoid 免费,发布在两个地方:

- [**Thunderstore**](https://thunderstore.io/c/voices-of-the-void/p/Pelmentor/Multivoid/)(通过 r2modman 或 Thunderstore Mod Manager),或
- 本仓库的 [**Releases 页面**](https://github.com/VOTV-MP/Multivoid/releases)。

每个发布版本都由本仓库的公开 CI 构建,并列出其构建所用的提交(`source:`)以及 zip 包的 SHA-256。

## 安装

你需要 Windows 上的 Voices of the Void 0.9.0n([在 itch.io 免费获取](https://mrdrnose.itch.io/votv)),或通过 Proton 在 Linux 上运行。

1. 通过 **r2modman** 安装(推荐:它会为你配置加载器),或手动安装。
2. **备份你的存档。**
3. 启动游戏。主菜单中会出现 **Multiplayer** 按钮。

手动安装、更新、Linux(Proton)、问题排查与卸载:[docs/install.md](../install.md)。

## 游玩

- **主持:** 点击 Multiplayer,然后主持你的存档。你可以设置玩家上限(包括你自己):2(默认)、4、8 或 16。
- **加入:** 在内置的**服务器浏览器**中选择一局游戏,或使用 **Join by IP** 输入主持者的地址。
- **默认离线:** 在你于 Settings > Multiplayer: Connection 中开启 **Online services** 之前,Multivoid 不会联系任何服务器,无论是我们的还是别人的。在你自己的网络中游玩、使用 Join by IP,或通过 Radmin 之类的 VPN LAN 游玩,都不需要别的。开启后可使用公开服务器列表、在列表中显示你主持的游戏(主持的游戏无论隐藏还是公开都会在列表中登记,因此列表会知道它的地址;加入码就是这样工作的)、通过我们的中继加入而无需转发端口,以及更新和鸣谢检查。正在进行的游戏会保持连接,直到结束。Join by code 同样使用服务器列表,因此需要开启 Online services。
- **端口:** **Automatic** 模式的游戏只需开启 Online services,无需其他设置:服务器列表会为你们牵线,因此无需任何人转发端口。在 **Open port** 模式的游戏中,朋友直接连接到主持者的电脑:主持者为它转发一个 UDP 端口,或者大家在自己的网络中游玩,那样无需转发。
- **不使用服务器列表:** 以 **Hidden** 设置主持一局 Open port 游戏;朋友在你自己的网络中或通过 Radmin 之类的 VPN LAN 使用 Join by IP。开启 Online services 时,隐藏的 Open port 游戏仍会向服务器列表登记它的地址、名称、版本和玩家人数(不含玩家名字),以便朋友通过加入码加入;关闭 Online services 时,不会向我们的服务器发送任何数据。
- 按 **F1**:在世界中打开工具窗口,在主菜单中打开服务器浏览器。按 **T** 打开聊天,按 **F12** 保存截图。这些按键和语音按键可在 Settings > Binds 中更改。内置语音聊天。
- 出问题了?打开 **Settings > Multiplayer: Help > Report a bug**:它会保存一个日志 zip 包,其中其他玩家的地址和你的用户文件夹已被替换为占位符。请在 GitHub 上提交 [issue](https://github.com/VOTV-MP/Multivoid/issues/new) 并附上该 zip 包。错误报告只在 GitHub 上受理。优质的报告会被列入致谢。

## 已实现的功能

- **看得见、听得到的玩家:** 完整的角色身体与你的皮肤、动画、布娃娃效果、带延迟显示的名牌、文字聊天和 3D 语音聊天。
- **随时加入:** 加入者会收到主持者的整个世界,即使正处于事件、下载或驾驶过程中。
- **共享的同一个世界:** 可以拾取、搬运和投掷的物理道具;垃圾与垃圾堆;生物与 NPC;世界事件与天气;门、灯、开关、密码键盘和终端;睡眠、伤害、食物;ATV。
- **一起处理信号:** 天线、ping、捕获信号、下载、解码、回放机、硬盘与机架、笔记本电脑和信号数据库。
- **所有人使用相同的构建版本:** 同一局游戏中的每位玩家都需要相同的 Multivoid 构建版本。版本不匹配的玩家在加入前会被告知原因;旧版本之间仍可继续一起游玩,更新绝不强制。

各系统的完成程度:[docs/status.md](../status.md)。

### 已知限制

- 客户端暂时无法建造:只有主持者可以放置、修理或拆除墙壁、海报和钉子。
- 部分爆炸尚未同步。
- 16 人上限已用负载测试节点测试;尚未进行过真实的 16 人游戏。
- Multivoid 仅支持游戏版本 0.9.0n。不支持 0.10 预览版。

## 语言

目前自带英语和中文(部分)。任何人都可以翻译界面,无需编程:[src/votv-coop/locale/README.md](../../src/votv-coop/locale/README.md)。

## 工作原理

Multivoid 是放在标准 UE4SS 模组文件夹中的一个 DLL。UE4SS 只负责加载它:该 DLL 不从 UE4SS 导入任何内容,并自带反射、钩子、网络和界面。它通过反射驱动游戏自身的类,因此没有资源编辑,也没有重新打包的游戏文件。

主持者对世界、随机性和生物拥有权威;客户端只说明想做什么,由主持者执行。网络上传输 14 条不可靠的姿态与状态流、一条语音流,以及一条可靠有序、分为三个优先级通道的信道,共承载 297 种消息类型。

更多内容:[docs/architecture.md](../architecture.md)(概览)和 [docs/code-map.md](../code-map.md)(各部分所在位置)。版本由*游戏版本 + 构建号*组成,在游戏中显示为 `Multivoid 0.9.0n b<N>`:[docs/release.md](../release.md)。

## 从源码构建

[BUILDING.md](../../BUILDING.md) 介绍了本地工具链(Visual Studio、vcpkg),以及无需本地工具链、通过 GitHub Actions 从 fork 构建的方法。[CONTRIBUTING.md](../../CONTRIBUTING.md) 是修改代码的规则手册。欢迎提交 pull request:如果你在 fork 中改进了 Multivoid,请发到这里,让所有玩家都能用上。

**Fork 还是 pull request?** 如果你相信自己能做得更好,并且能长年累月地维护一个模组,那就 fork Multivoid。如果不能,请提交 pull request。它不必完美:我们会审阅,并在需要的地方继续完善。

## 路线图

我们的方向:
- **整个游戏一起玩。** 让每个生物、事件和设备对所有玩家都一样,让客户端玩家能像主持者一样建造基地,还有洞穴(目前合作模式下还不能进入)。
- **持续运行的服务器。** 游戏自己运行,屏幕前不需要有人:朋友来来去去,主持者不在时世界照常运转。
- **更大的服务器。** 超过现在的 16 人,并为主持者提供管理这么多人所需的工具。
- **Voices of the Void 0.10:** 等稳定版发布后再适配。在那之前,Multivoid 继续使用 0.9.0n。

## 关于本项目

我在 2023 年发现了 VOTV,玩了好几个星期,此后每年都会回来看看有什么新内容。每一局都是很棒的单人体验,最终我想把它分享出来。

我从十岁起就在做模组:先是 GTA:SA 的小型地图项目,然后是带有自制玩法模式的 SA-MP 服务器、Minecraft 服务器,以及用 Cheat Engine 做的汇编级模组。SA-MP 和 MTA 这样的项目让我看到了如何为一款从未有过多人模式的游戏加入多人功能,Multivoid 遵循它们的原则。

我设计架构、指导工作、进行测试,并做出每一个发布决定。代码借助 AI 工具(Claude)、通过 MCP 使用的 IDA,以及读取游戏 Blueprint 字节码的工具编写。完整的历史记录是公开的。

— Pelmentor

### 致谢

所有以代码、报告或审阅改进过本模组的人,都列在 [docs/credits.md](../credits.md) 中,并注明了各自的贡献:

**代码:** [Ghezra](https://github.com/Ghezra) · [arigalit](https://github.com/arigalit) · [petmav](https://github.com/petmav) · [Shinobu2](https://github.com/Shinobu2) · [Wigard](https://github.com/wigarddev) · [Prys](https://github.com/prysthedev) · Tarangok · Marlore · [gust138](https://github.com/gust138) · [AwazonDotCom](https://github.com/AwazonDotCom) · [huoyan1231](https://github.com/huoyan1231) · [Slintchen](https://github.com/Slintchen) · [archhn0madd](https://github.com/archhn0madd) · hediiiqq · [ElvardFIC](https://github.com/ElvardFIC) 和 [AquaFishhh](https://github.com/AquaFishhh)

**审阅与设计:** Moddy([Relay](https://github.com/modestimpala/Relay)) · SentientYeet

**社区:** Mkola(Discord、视频和短视频)

**前人的工作,谨致谢意:**
- [MTA:SA](https://github.com/multitheftauto/mtasa-blue):Multivoid 所遵循的架构(未复制任何 MTA 代码)。
- [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS):加载器、开发工具,以及注明出处后移植的反射算法。
- VoidTogether:VOTV 的第一次多人联机尝试,在设计本项目时研究过它。未取用任何代码;如果使用了它的某个想法,代码中会注明出处。

## 法律声明

Multivoid 是一个仅使用钩子的模组:不包含任何 Voices of the Void 的代码或资源。代码采用 [MIT 许可证](../../LICENSE)。所有随附组件的许可证文本见 [THIRD-PARTY-NOTICES.md](../../THIRD-PARTY-NOTICES.md),发布 zip 包内也附有。可选的初始皮肤 pak(`scientists.pak`)是对第三方游戏资源的社区转换作品,不受 MIT 许可证覆盖。Multivoid 与 VOTV 的作者没有任何关联。
