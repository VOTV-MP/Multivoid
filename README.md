# Multivoid

English · [Русский](docs/readme/ru.md) · [简体中文](docs/readme/zh-cn.md) · [Português (Brasil)](docs/readme/pt-br.md) · [Español](docs/readme/es.md) · [Deutsch](docs/readme/de.md) · [Français](docs/readme/fr.md)

**Multiplayer for Voices of the Void.** Drop-in co-op for a single-player Unreal Engine 4.27 game, with no original game files modified.

[![Latest build](https://img.shields.io/github/v/release/VOTV-MP/Multivoid?include_prereleases&label=latest%20build&color=2ea44f&style=flat-square)](https://github.com/VOTV-MP/Multivoid/releases)&nbsp;&nbsp;
[![Discord](https://img.shields.io/badge/Discord-5865F2?style=flat-square&logo=discord&logoColor=white)](https://discord.gg/bA6tGBvGMN)&nbsp;&nbsp;
[![Support on Boosty](https://img.shields.io/badge/Support%20on%20Boosty-F15F2C?style=flat-square&logo=boosty&logoColor=white)](https://boosty.to/pelmentor)

Voices of the Void (VOTV) is a single-player game about running a signal observatory alone. Multivoid lets you run it together: host your save, and friends join your world. It is in **alpha**: builds are dev prereleases for game version **0.9.0n**.

## Get it

Multivoid is free and is published in two places:

- [**Thunderstore**](https://thunderstore.io/c/voices-of-the-void/p/Pelmentor/Multivoid/) (through r2modman or the Thunderstore Mod Manager), or
- the [**Releases page**](https://github.com/VOTV-MP/Multivoid/releases) of this repository.

Every release is built by this repository's public CI and lists the commit it was built from (`source:`) and the SHA-256 of the zip.

## Install

You need Voices of the Void 0.9.0n ([free on itch.io](https://mrdrnose.itch.io/votv)) on Windows, or on Linux through Proton.

1. Install through **r2modman** (recommended: it sets up the loader for you), or by hand.
2. **Back up your saves.**
3. Start the game. A **Join a game** button appears in the main menu.

Manual install, updating, Linux (Proton), troubleshooting and uninstalling: [docs/install.md](docs/install.md).

## Play

- **Host:** **Start game** in the main menu, pick a save, then **Host this game (multiplayer)**. For a new world, make it with New game first. You set the player limit, yourself included: 2, 4 (the default), 8 or 16.
- **Join:** **Join a game** in the main menu opens the **server browser**: pick a game there, or use **Join by code**, or **Join by IP** with the host's IP.
- **Master server and relay** is on by default, so the server list, join codes and joining without port forwarding work right away. It runs on our server, `master.multivoid.dev`, and our relays, one in the USA and one in Europe. Multivoid contacts the server when the server browser opens, when you host a game, and when you join one from the list or by code, not when you just start the game. The server lists games, introduces you to the host, and answers the update and credits checks. When two players of a NAT traversal / relay game cannot connect directly, one of the relays carries their traffic. You need no account, and there is no telemetry. The server and the relays keep connection logs. The server's hold IP addresses, the key that identifies your copy of the mod, the names of hosted games, and which game was joined.
- **What the list shows about a game:** its name (the host's nickname and "'s game", unless they type another or hide their nickname), the save's name, the day and mode, the version, the player count, the host's description, and whether it has a password, cheats or custom content. It also shows the nicknames of everyone in it and how long they have played, unless the game has a password or the host turns off **Show the players of my game in the list** (Settings > Multiplayer: Hosting). To keep your own nickname out of the player lists, the name search and the default name of a game you host, turn off **Show my name in server lists** (Settings > Multiplayer: Profile). It takes full effect from the next game you join or host.
- **Who can learn an IP:** the list never shows one. But anyone who tries to join a port forwarding game, or a NAT traversal / relay one whose host has not chosen **Relay only (hides your IP)** (Settings > Multiplayer: Connection > Route (ICE)), can learn the host's IP. A host sees the IP of a player who connects directly. When you host with NAT traversal / relay, your PC pings each of our relays (USA, Europe) to choose the nearest, so each of them sees your IP. When you join a game hosted with NAT traversal / relay, the relay that game uses, in the USA or in Europe, sees your IP, even if you end up connected directly.
- **To turn it off:** Settings > Multiplayer: Connection > Master server and relay (the **Multiplayer** button in the game's Settings opens the mod's settings). Then Multivoid contacts no server, unless you set a master server of your own or open the model catalog (below). Join by IP still works, on your own network or over a VPN LAN such as Radmin, and so does hosting with **Port forwarding (UDP)** with **Show in the server browser** unticked. Turned off during a game, it takes effect when that game ends.
- **Ports:** a **NAT traversal / relay** game needs Master server and relay on and no other setup: the server list introduces you, so nobody forwards a port. In a **Port forwarding (UDP)** game friends connect straight to the host's PC: the host forwards a UDP port to it, or you all play on your own network, where no forwarding is needed. Choose it in Settings > Multiplayer: Connection > Connection type.
- **Your files** (the player key, settings, bans, guests' inventories, your skins) are kept in the mod's folder, which an update through a mod manager empties. To keep them somewhere else, choose a folder in Settings > Multiplayer: Mod files; see [Your files](docs/install.md#your-files).
- **Not in the server list:** untick **Show in the server browser** when you host, and only friends with your join code find the game. So that the code works, it still registers its IP, name (by default with your nickname, unless you hide it in server lists), version and player count with our server, but not who is playing. With Master server and relay off, nothing is sent to our server and there is no code: host a port forwarding game with that box unticked, and friends use Join by IP on your own network or over a VPN LAN such as Radmin.
- **Skins** in the main menu and the pause menu shows every skin as a picture. Its tab **Model catalog** finds Half-Life player models, downloads one and puts it on; while you use it, it reads from GitHub, which sees your IP address. **Convert a model** makes a skin of a `.mdl` file you have.
- **F1** opens the server browser in the main menu, and in a world the cheat menu, once "Cheats" is turned on in Settings > Multiplayer: Co-op rules (it is off by default); with cheats on, **Home** turns the free camera on and off. **T** opens chat and **F12** saves a screenshot. These keys and the voice keys can be changed in Settings > Binds. Voice chat is built in.
- Something broke? Open **Settings > Multiplayer: Help > Report a bug**: it saves a zip of the logs, with other players' addresses and your user folder replaced by placeholders. Open an [issue on GitHub](https://github.com/VOTV-MP/Multivoid/issues/new) and attach the zip. Bug reports are taken on GitHub only. Good reports are credited.

## What works

- **Players you can see and hear:** full bodies with your skins, animation, ragdolls, nameplates with health, hunger and sleep, text chat and 3D voice chat.
- **Join at any time:** a joiner receives the host's whole world, even mid-event, mid-download or mid-drive.
- **One shared world:** physics props you pick up, carry and throw; trash and piles; creatures and NPCs; world events and weather; doors, lights, switches, keypads and terminals; sleep, damage, food; the ATV.
- **The signal work, together:** the dish, ping, signal catch, downloads, decoding, the playback deck, drives and racks, the laptop and the signal database.
- **Same build for everyone:** every player in a game needs the same Multivoid build. A mismatched build is told why before it joins; older builds keep playing with each other, and updates are never forced.

How far each system is: [docs/status.md](docs/status.md).

### Known limits

- Clients can lay and take up rugs and put up and take down posters; only the host can place, fix or take walls and nails for now.
- Some explosions are not shared yet.
- The 16-player limit is tested with load peers; a real 16-player session has not been played yet.
- Multivoid runs on game version 0.9.0n only. The 0.10 preview is not supported.

## Languages

The interface ships in English, Russian and Chinese and follows the language you choose in the game. Anyone can add another or correct one of these, no programming needed: [src/votv-coop/locale/README.md](src/votv-coop/locale/README.md).

## How it works

Multivoid is one DLL in a standard UE4SS mod folder. UE4SS only loads it: the DLL imports nothing from it and brings its own reflection, hooks, networking and UI. It drives the game's own classes through reflection, so there are no asset edits and no repacked game files.

The host is authoritative for the world, randomness and creatures; a client names what it wants to do and the host performs it. The network carries 15 unreliable pose and state streams, a voice stream, and a reliable ordered channel on three priority lanes carrying 323 message kinds.

More: [docs/architecture.md](docs/architecture.md) (the overview), [docs/rules.md](docs/rules.md) (which settings the host decides and which are yours) and [docs/code-map.md](docs/code-map.md) (where everything lives). The version is the pair *game version + build number*, shown as `Multivoid 0.9.0n b<N>` in the game: [docs/release.md](docs/release.md).

## Build from source

[BUILDING.md](BUILDING.md) covers the local toolchain (Visual Studio, vcpkg) and building from a fork with GitHub Actions, with no local toolchain needed. [CONTRIBUTING.md](CONTRIBUTING.md) is the rulebook for changes. Pull requests are welcome: if you have improved Multivoid in a fork, send it here so every player gets it.

**Fork or pull request?** Fork Multivoid if you believe you can do better and can keep a mod maintained for months and years. If not, send a pull request instead. It does not have to be perfect: we review it and finish it where it needs work.

## Roadmap

Where this is going:
- **The whole game together.** Every creature, event and machine the same for all players, guests who build the base as the host does, and the caves, which a co-op game keeps closed for now.
- **A server that stays on.** The game running by itself, with nobody at the screen: friends come and go, and the world is there without its host.
- **Bigger servers.** More than the sixteen players of today, and the tools a host needs to keep such a crowd in order.
- **Voices of the Void 0.10,** once it has a stable build. Until then Multivoid stays on 0.9.0n.

## About the project

I discovered VOTV in 2023, played it for weeks, and have come back every year since to explore what's new. Every run was a great solo experience, and eventually I wanted to share it.

I've been modding since I was ten: small map projects in GTA:SA, then a SA-MP server with my own gamemode, Minecraft servers, and assembly-level mods with Cheat Engine. Projects like SA-MP and MTA showed me how multiplayer gets added to a game that never had it, and Multivoid follows their principles.

I design the architecture, direct the work, test it and make every release decision. The code is written with AI tools (Claude), IDA over MCP and tools that read the game's Blueprint bytecode. The whole history is public.

— Pelmentor

### Credits

Everyone who changed the mod, in code, reports or review, is in [docs/credits.md](docs/credits.md), with what each one did:

**Code:** [Ghezra](https://github.com/Ghezra) · [arigalit](https://github.com/arigalit) · [petmav](https://github.com/petmav) · [Shinobu2](https://github.com/Shinobu2) · [Wigard](https://github.com/wigarddev) · [Prys](https://github.com/prysthedev) · [rqwq](https://github.com/rqwq) · [Kit1112](https://github.com/Kit1112) · Tarangok · Marlore · [gust138](https://github.com/gust138) · [AwazonDotCom](https://github.com/AwazonDotCom) · [huoyan1231](https://github.com/huoyan1231) · [Slintchen](https://github.com/Slintchen) · [archhn0madd](https://github.com/archhn0madd) · hediiiqq · [ElvardFIC](https://github.com/ElvardFIC) and [AquaFishhh](https://github.com/AquaFishhh)

**Review and design:** Moddy ([Relay](https://github.com/modestimpala/Relay)) · SentientYeet

**Community:** Mkola (Discord, videos and shorts) · [wootguy](https://github.com/wootguy) (the catalog of Half-Life player models)

**Prior art, with thanks:**
- [MTA:SA](https://github.com/multitheftauto/mtasa-blue): the architecture Multivoid follows (no MTA code is copied).
- [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS): the loader, the development tool, and the reflection algorithms ported with attribution.
- VoidTogether: the first multiplayer attempt for VOTV, studied while designing this one. No code was taken; where one of its ideas is used, the code cites it.

## Legal

Multivoid is a hook-only mod: it contains no Voices of the Void code or assets. The code is under the [MIT License](LICENSE). The licence texts of every bundled component are in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md), inside the release zip too. The optional starter-skin pak (`scientists.pak`) is a community conversion of third-party game assets and is not covered by the MIT licence. Multivoid is not affiliated with the VOTV authors.
