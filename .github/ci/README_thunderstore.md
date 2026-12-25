# Multivoid

**Multiplayer for Voices of the Void.** Drop-in co-op for a single-player Unreal Engine 4.27 game, with no original game files modified.

Voices of the Void (VOTV) is a single-player game about running a signal observatory alone. Multivoid lets you run it together: host your save, and friends join your world. It is in **alpha**: builds are dev prereleases for game version **0.9.0n**.

## Requirements

- Your own copy of **Voices of the Void 0.9.0n** ([free on itch.io](https://mrdrnose.itch.io/votv)), on Windows or on Linux through Proton.
- Multivoid runs on game version 0.9.0n only. The 0.10 alpha preview is not supported yet.
- Every player in a game needs the same Multivoid build. A mismatched build is told why before it joins.

## Install and update

Install Multivoid through the mod manager (r2modman or the Thunderstore Mod Manager). It sets up the loader for you; there is nothing else to configure. Update the same way. **Back up your saves** first.

Start the game: a **Join a game** button appears in the main menu. Manual install and troubleshooting: [install guide](https://github.com/VOTV-MP/Multivoid/blob/main/docs/install.md).

## How to play

- **Host:** **Start game** in the main menu, pick a save, then **Host this game (multiplayer)**. For a new world, make it with New game first. You set the player limit, yourself included: 2 (the default), 4, 8 or 16.
- **Join:** **Join a game** in the main menu opens the **server browser**: pick a game there, or use **Join by code**, or **Join by IP** with the host's address.
- **Offline by default:** Multivoid contacts no server, ours or anyone's, until you turn on **Online services** in Settings > Multiplayer: Connection. Playing on your own network, with Join by IP, or over a VPN LAN such as Radmin needs nothing else. Turn it on for the public server list, listing your hosted game (a hosted game registers with the list, hidden or listed, so the list then knows its address; that is how a join code works), joining through our relay without port forwarding, and update and credits checks. Turned off during a game, it takes effect when that game ends. Join by code also uses the server list, so it needs Online services.
- **Ports:** an **Automatic** game needs Online services and no other setup: the server list introduces you, so nobody forwards a port. In an **Open port** game friends connect straight to the host's PC: the host forwards a UDP port to it, or you all play on your own network, where no forwarding is needed.
- **Without the server list:** host an Open port game set to **Hidden**, and friends use Join by IP on your own network or over a VPN LAN such as Radmin. With Online services on, a hidden Open port game still registers its address, name, version and player count with the server list (no player names) so friends can join by code; with Online services off, nothing is sent to our servers.
- **F1** opens the server browser in the main menu, and in a world the cheat menu, once "Cheats" is turned on in Settings > Multiplayer: Co-op rules (it is off by default); with cheats on, **Home** turns the free camera on and off. **T** opens chat and **F12** saves a screenshot. These keys and the voice keys can be changed in Settings > Binds. Voice chat is built in.

## What works

- **Players you can see and hear:** full bodies with your skins, animation, nameplates with ping, text chat and 3D voice chat.
- **Join at any time:** a joiner receives the host's whole world, even mid-event, mid-download or mid-drive.
- **One shared world:** physics props, trash, creatures and NPCs, world events and weather, doors, lights, terminals, sleep, damage, food, the ATV.
- **The signal work, together:** the dish, ping, downloads, decoding, the playback deck, drives, the laptop and the signal database.

Known limit: clients cannot build yet; only the host places, fixes or takes walls, posters and nails.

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
