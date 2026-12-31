# Multivoid

**Multiplayer for Voices of the Void.** Drop-in co-op for a single-player Unreal Engine 4.27 game, with no original game files modified.

Voices of the Void (VOTV) is a single-player game about running a signal observatory alone. Multivoid lets you run it together: host your save, and friends join your world. It is in **alpha**: builds are dev prereleases for game version **0.9.0n**.

## Requirements

- Your own copy of **Voices of the Void 0.9.0n** ([free on itch.io](https://mrdrnose.itch.io/votv)), on Windows or on Linux through Proton.
- Multivoid runs on game version 0.9.0n only. The 0.10 alpha preview is not supported yet.
- Every player in a game needs the same Multivoid build. A mismatched build is told why before it joins.

## Install and update

Install Multivoid through the mod manager (r2modman or the Thunderstore Mod Manager). It sets up the loader for you; there is nothing else to configure. **Back up your saves** first. Update the same way, but note that **an update empties the mod's folder**, where your settings, player key, bans and your guests' inventories are. To keep them, copy them out before the update and back after it: [which files](https://github.com/VOTV-MP/Multivoid/blob/main/docs/install.md#your-files).

Start the game: a **Join a game** button appears in the main menu. Manual install and troubleshooting: [install guide](https://github.com/VOTV-MP/Multivoid/blob/main/docs/install.md).

## How to play

- **Host:** **Start game** in the main menu, pick a save, then **Host this game (multiplayer)**. For a new world, make it with New game first. You set the player limit, yourself included: 2, 4 (the default), 8 or 16.
- **Join:** **Join a game** in the main menu opens the **server browser**: pick a game there, or use **Join by code**, or **Join by IP** with the host's IP.
- **Master server and relay** is on by default, so the server list, join codes and joining without port forwarding work right away. It runs on our server, `master.multivoid.dev`, and our relays, one in the USA and one in Europe. Multivoid contacts the server when the server browser opens, when you host a game, and when you join one from the list or by code, not when you just start the game. The server lists games, introduces you to the host, and answers the update and credits checks. When two players of a NAT traversal / relay game cannot connect directly, one of the relays carries their traffic. You need no account, and there is no telemetry. The server and the relays keep connection logs. The server's hold IP addresses, the key that identifies your copy of the mod, the names of hosted games, and which game was joined.
- **What the list shows about a game:** its name (the host's nickname and "'s game", unless they type another or hide their nickname), the save's name, the day and mode, the version, the player count, the host's description, and whether it has a password, cheats or custom content. It also shows the nicknames of everyone in it and how long they have played, unless the game has a password or the host turns off **Show the players of my game in the list** (Settings > Multiplayer: Hosting). To keep your own nickname out of the player lists, the name search and the default name of a game you host, turn off **Show my name in server lists** (Settings > Multiplayer: Profile). It takes full effect from the next game you join or host.
- **Who can learn an IP:** the list never shows one. But anyone who tries to join a port forwarding game, or a NAT traversal / relay one whose host has not chosen **Relay only (hides your IP)** (Settings > Multiplayer: Connection > Route (ICE)), can learn the host's IP. A host sees the IP of a player who connects directly. When you host with NAT traversal / relay, your PC pings each of our relays (USA, Europe) to choose the nearest, so each of them sees your IP. When you join a game hosted with NAT traversal / relay, the relay that game uses, in the USA or in Europe, sees your IP, even if you end up connected directly.
- **To turn it off:** Settings > Multiplayer: Connection > Master server and relay (the **Multiplayer** button in the game's Settings opens the mod's settings). Then Multivoid contacts no server, unless you set a master server of your own or open the model catalog (below). Join by IP still works, on your own network or over a VPN LAN such as Radmin, and so does hosting with **Port forwarding (UDP)** with **Show in the server browser** unticked. Turned off during a game, it takes effect when that game ends.
- **Ports:** a **NAT traversal / relay** game needs Master server and relay on and no other setup: the server list introduces you, so nobody forwards a port. In a **Port forwarding (UDP)** game friends connect straight to the host's PC: the host forwards a UDP port to it, or you all play on your own network, where no forwarding is needed. Choose it in Settings > Multiplayer: Connection > Connection type.
- **Not in the server list:** untick **Show in the server browser** when you host, and only friends with your join code find the game. So that the code works, it still registers its IP, name (by default with your nickname, unless you hide it in server lists), version and player count with our server, but not who is playing. With Master server and relay off, nothing is sent to our server and there is no code: host a port forwarding game with that box unticked, and friends use Join by IP on your own network or over a VPN LAN such as Radmin.
- **Skins** in the main menu and the pause menu shows every skin as a picture. Its tab **Model catalog** finds Half-Life player models, downloads one and puts it on; while you use it, it reads from GitHub, which sees your IP address. **Convert a model** makes a skin of a `.mdl` file you have.
- **F1** opens the server browser in the main menu, and in a world the cheat menu, once "Cheats" is turned on in Settings > Multiplayer: Co-op rules (it is off by default); with cheats on, **Home** turns the free camera on and off. **T** opens chat and **F12** saves a screenshot. These keys and the voice keys can be changed in Settings > Binds. Voice chat is built in.

## What works

- **Players you can see and hear:** full bodies with your skins, animation, nameplates with health, hunger and sleep, text chat and 3D voice chat.
- **Join at any time:** a joiner receives the host's whole world, even mid-event, mid-download or mid-drive.
- **One shared world:** physics props, trash, creatures and NPCs, world events and weather, doors, lights, terminals, sleep, damage, food, the ATV.
- **The signal work, together:** the dish, ping, downloads, decoding, the playback deck, drives, the laptop and the signal database.

Known limit: clients can lay and take up rugs and put up and take down posters, but only the host can place, fix or take walls and nails for now.

## Bug reports

Open **Settings > Multiplayer: Help > Report a bug**: it saves a zip of the logs, with other players' addresses and your user folder replaced by placeholders. Open an [issue on GitHub](https://github.com/VOTV-MP/Multivoid/issues/new) and attach the zip. Bug reports are taken on GitHub only; Discord is for chat and finding people to play with.

## Links

- [GitHub](https://github.com/VOTV-MP/Multivoid) (source, releases, issues)
- [Website](https://multivoid.dev)
- [Discord](https://discord.gg/bA6tGBvGMN)
- [Support on Boosty](https://boosty.to/pelmentor)

Multivoid is published on Thunderstore and on the [GitHub Releases page](https://github.com/VOTV-MP/Multivoid/releases).

Everyone who made Multivoid is in the [credits](https://github.com/VOTV-MP/Multivoid/blob/main/docs/credits.md).

## Legal

Hook-only mod: it contains no VOTV code or assets. The code is under the MIT License. The optional starter-skin pak (`scientists.pak`) is a community conversion of third-party assets and is not covered by the MIT license. Not affiliated with the VOTV authors.
