# Multivoid

> **Multiplayer for Voices of the Void.**
> A mod that adds drop-in co-op to a single-player UE4.27 game —
> **no original game files are modified**.

[![Join the Discord](https://img.shields.io/badge/Discord-join%20the%20community-5865F2?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/bA6tGBvGMN)
[![Support on Boosty](https://img.shields.io/badge/Boosty-support%20the%20project-FF7C00?style=for-the-badge)](https://boosty.to/pelmentor)

| | |
|--|--|
| **Install** | [**Multivoid on Thunderstore**](https://thunderstore.io/c/voices-of-the-void/p/Pelmentor/Multivoid/) — through r2modman or the Thunderstore Mod Manager, which set the loader up for you ([other routes](docs/install.md)) |
| **Current build** | the newest `.zip` on the [Releases page](https://github.com/VOTV-MP/Multivoid/releases) (dev prereleases; the zip name and the in-game banner carry the identity) |
| **Game target** | Voices of the Void Alpha **0.9.0n** |
| **Status** | Alpha — dev prereleases published for testing; no stable release yet |
| **Players** | up to **8** (host + 7) |
| **Platform** | Windows · UE4.27 · LAN + Internet |
| **Website** | [multivoid.dev](https://multivoid.dev) |
| **Community** | [Discord](https://discord.gg/bA6tGBvGMN) — chat about the project, ask questions, report bugs |
| **Support** | [Boosty](https://boosty.to/pelmentor) — **the mod is free and always will be**; this covers the master-server VPS and the tooling bill |

---

## What works today

- **LAN and Internet sessions** — one host and up to fifteen clients (the host sets the limit, two by default); direct IP or the built-in
  **server browser** backed by the official master server (NAT traversal via signaling + TURN).
  Lobbies advertise `game + build`; a mismatched peer is refused before joining, and old cohorts
  keep playing together — updates are never forced.
- **Visible remote players** — full body, IK feet, per-player skins, animated locomotion, ragdolls,
  floating nameplates with nickname and ping, text chat, 3D positional **voice chat**.
- **Join at any time** — a connecting client receives the host's full world state, and joining
  mid-event, mid-download or mid-drive is handled per system, never "don't join during X".
- **Synced world** — physics props (pickup, carry, throw, per-grab authority, identity that survives
  saves and rejoins), piles and trash collection, NPCs and creatures (host-simulated, including the
  kerfur prop-to-NPC cycle), world events, weather, doors, lights, switches, keypads, terminals,
  sleep, damage, the ATV, and world props that change over time (the host owns the clock).
- **The signal-processing pipeline** — dish control, ping, signal catch, downloads, decoding, the
  playback deck, drives and racks, the laptop, and the meadow signal database: one authority per
  axis, with the desk's audio feedback mirrored to observers.
- **Infrastructure** — ships as a standard UE4SS mod folder with **zero imports from UE4SS** (the
  reflection, hooks, transport and UI are the mod's own); an official master server for the lobby
  list, signaling and an informational update check.

The per-system answer to "how far along is it" is [docs/status.md](docs/status.md). There is
deliberately no single "N% done" figure: a co-op mod is finished system by system.

## How it works

VOTV runs on Unreal Engine 4.27. The mod is one DLL in a standard UE4SS mod folder
(`Mods\Multivoid\dlls\main.dll` + `enabled.txt`). UE4SS, or r2modman's unreal-shimloader, only
*loads* it: the DLL imports nothing from it. The mod resolves the engine's reflection primitives
with its own signatures, drives the game's own classes and functions through reflection, and hooks
where reflection cannot see. No asset edits, no repacked paks.

Transport is GameNetworkingSockets: 14 unreliable pose and state streams, a voice stream beside
them, and one reliable ordered channel whose payloads are 285 message kinds. Each machine's engine
re-derives animation, physics and rendering from the streamed state. The host is authoritative for
world state, randomness and NPC simulation; a client acts by naming an intent that the host
performs.

The code splits along one principle: `src/votv-coop/src/ue_wrap/` wraps the engine and holds no
gameplay; `src/votv-coop/src/coop/` holds gameplay and network and reaches the engine only through
the wrapper. [docs/architecture.md](docs/architecture.md) is the one-read overview and
[docs/code-map.md](docs/code-map.md) says where every concept lives.

## Versioning

The version identity is the pair **(game version, build number)**: `Multivoid 0.9.0n b<N>` in the
in-game banner, in the DLL's own version resource, and in the release tag. The game target bumps
when the mod adapts to a new VOTV build; the build number is the wire-protocol revision and bumps
with every release and every wire change. The zip is named `Pelmentor-Multivoid-0.9.<N>.zip` because
mod managers require a numeric `major.minor.patch`; it is the same pair, not a third axis. Join
compatibility is byte-equality on the pair, per lobby. Source of truth:
[`src/votv-coop/CMakeLists.txt`](src/votv-coop/CMakeLists.txt).

## Quick start

### For players

> **There is no stable release yet.** Every build on the [Releases page](https://github.com/VOTV-MP/Multivoid/releases)
> is a dev build, and everyone playing one is a tester. Expect bugs, and please report them on
> [Discord](https://discord.gg/bA6tGBvGMN); good reports get credited. What to attach:
> [docs/install.md](docs/install.md).

One zip, two ways to install it: through **r2modman** (recommended; it sets up the loader itself)
or manually into the game's UE4SS `Mods\` folder. Launch, and a **Multiplayer** button appears in
the main menu. No port forwarding needed. Full steps, updating, troubleshooting and uninstalling:
[docs/install.md](docs/install.md).

### For developers

[BUILDING.md](BUILDING.md) covers the local toolchain and building via GitHub Actions from a fork
(no local toolchain needed). [CONTRIBUTING.md](CONTRIBUTING.md) is the rulebook: the rules a change
must respect, how it is tested, and the shape a commit and a doc must have.

```powershell
cmake -B build/votv-coop -S src/votv-coop -G "Visual Studio 16 2019" -A x64
cmake --build build/votv-coop --config Release
```

## Repository layout

| Path | What |
|--|--|
| [`docs/`](docs/README.md) | **Start here** — the documentation index |
| [`src/votv-coop/`](src/votv-coop/) | The mod: `ue_wrap` / `coop` / `ui` / `harness` / `loader` |
| [`server/`](server/) | The master server and the signaling relay, in Rust |
| [`reference/`](reference/) | Vendored read-only references (UE4SS, MTA:SA) |
| `Game_0.9.0n_HOST*/` | Local game installs. **Gitignored** — never committed |

## Roadmap

The long-term arc, in order; each phase gates the next ([docs/roadmap.md](docs/roadmap.md)):

| # | Phase | Status |
|--|--|--|
| 1 | **Functional co-op** — deep sync of VOTV's systems on the mod's own substrate | **in progress (current)** |
| 2 | **The arbiter** — per-element authority moves into a separate, engine-free server process; the host's game becomes an ordinary client of it | planned |
| 3 | **Sandbox mode** — VOTV's sandbox rules as an explicit, portable "mode" layer | planned |
| 4 | **Scripting substrate** — a sandboxed runtime over the engine and co-op APIs | planned |
| 5 | **Mode rules in script** — the co-op and sandbox rule sets as the first two resources; the C++ core stays native | planned |
| 6 | **Resource system** — custom modes and plugins as one mechanism | planned |
| 7 | **Dedicated server** — 24/7 hosting with no live player required | planned |
| 8 | **Resource infrastructure** — client-side resource download, sandboxing, public server browser | planned |

## Credits

Multivoid is written and directed by one person (Pelmentor) with heavy use of AI coding tools:
direction, architecture, testing and every release decision are mine; much of the code was written
with Claude. The full commit history is public, so you can judge the process as well as the result.

Everything else in it came from outside, as code, reports or review. If it changed the mod, it gets
a row; the full ledger is [docs/credits.md](docs/credits.md).

| Who | Kind | Contribution | Landed |
|--|--|--|--|
| **Pelmentor** | code | Architecture, direction, releases — the whole mod | 831 commits |
| **Claude** (Anthropic) | code | Implementation, across the whole mod | 1,367 commits |
| **Tarangok** | code | KO respawn, live skin preview, held-prop visibility, container extraction | 5 commits |
| **hediiiqq** | code | Dish mirror interpolation | 1 commit |
| [**arigalit**](https://github.com/arigalit) | code · report | ATV seat contention ([#9](https://github.com/VOTV-MP/Multivoid/pull/9)); join-time prop-count divergence; the grappling-hook lane ([#16](https://github.com/VOTV-MP/Multivoid/pull/16)); the drone timer, desk ping, sleeping bag, notebook, revive fire, cord plug and coffee machines ([#50](https://github.com/VOTV-MP/Multivoid/pull/50)); the Geom Octa in the NPC lane ([#48](https://github.com/VOTV-MP/Multivoid/pull/48)); an admin's crematorium order ([#57](https://github.com/VOTV-MP/Multivoid/pull/57)) | 15 commits · unreleased |
| [**huoyan1231**](https://github.com/huoyan1231) | code · report | CI and automated builds; the b125 host-log pack | 2 commits · b134 |
| **Marlore** | code · report | Nine symptoms in the trash carry ([#29](https://github.com/VOTV-MP/Multivoid/pull/29)); four were real and are fixed at the root | 6 commits · unreleased |
| [**archhn0madd**](https://github.com/archhn0madd) | code | Rejoin without a relaunch — the boot poll answered from the dying world | 1 commit |
| [**Wigard**](https://github.com/wigarddev) | code | A guest of a sandbox host came up in story ([#32](https://github.com/VOTV-MP/Multivoid/pull/32)), then ten more lanes from the VS 2022 link fix to the drone console ([#30](https://github.com/VOTV-MP/Multivoid/pull/30)-[#40](https://github.com/VOTV-MP/Multivoid/pull/40)) | 13 commits · unreleased |
| [**Shinobu2**](https://github.com/Shinobu2) | code | About twenty lanes in one request ([#45](https://github.com/VOTV-MP/Multivoid/pull/45)), adopted lane by lane | 23 commits · unreleased |
| [**Slintchen**](https://github.com/Slintchen) | code | The mod's UI in the player's language ([#41](https://github.com/VOTV-MP/Multivoid/pull/41)): the Chinese pack and the translator's guide | 1 commit, 2 co-authored · unreleased |
| [**AwazonDotCom**](https://github.com/AwazonDotCom) | code | A floppy row that lost its line breaks on a client, and a drive rack written by two lanes ([#53](https://github.com/VOTV-MP/Multivoid/pull/53)) | 2 commits · unreleased |
| [**gust138**](https://github.com/gust138) | code | A drive box changed twice that lost its last change, and a client's coin pickup credited before the host agreed ([#64](https://github.com/VOTV-MP/Multivoid/pull/64)) | 5 commits |
| [**Ghezra**](https://github.com/Ghezra) | code | A puppet's body shadowing its own flashlight ([#71](https://github.com/VOTV-MP/Multivoid/pull/71)), an empty battery that left the light on for the others ([#79](https://github.com/VOTV-MP/Multivoid/pull/79)), a link fix ([#66](https://github.com/VOTV-MP/Multivoid/pull/66)), the desk's signal view settings for every peer ([#81](https://github.com/VOTV-MP/Multivoid/pull/81)), a dish's whole slew sound on a client ([#82](https://github.com/VOTV-MP/Multivoid/pull/82)), the host's saves announced to every player ([#69](https://github.com/VOTV-MP/Multivoid/pull/69)), spills every peer sees ([#74](https://github.com/VOTV-MP/Multivoid/pull/74)), the vent crawler's break-in on every screen ([#78](https://github.com/VOTV-MP/Multivoid/pull/78)), one holder per prop ([#68](https://github.com/VOTV-MP/Multivoid/pull/68)), a can's lid and contents on every copy ([#67](https://github.com/VOTV-MP/Multivoid/pull/67)), a food's one author ([#76](https://github.com/VOTV-MP/Multivoid/pull/76)), one set of ambient creatures ([#83](https://github.com/VOTV-MP/Multivoid/pull/83)), every plant the host's ([#80](https://github.com/VOTV-MP/Multivoid/pull/80)), a woodchipper's fuel and switch the host's on every peer ([#88](https://github.com/VOTV-MP/Multivoid/pull/88)), a disc full of server data crossing between peers and a client's module row bought by the host ([#86](https://github.com/VOTV-MP/Multivoid/pull/86)), a toolgun's freeze and make-static the host's ([#85](https://github.com/VOTV-MP/Multivoid/pull/85)); a walking mannequin every peer rolled and drove by itself, and that froze on anyone's gaze ([#84](https://github.com/VOTV-MP/Multivoid/pull/84)), a message kind of two bytes, room past 255 kinds ([#117](https://github.com/VOTV-MP/Multivoid/pull/117)), an MRE's contents the host's ([#108](https://github.com/VOTV-MP/Multivoid/pull/108)), a zip disk dropped in the drone sack filed on the host ([#111](https://github.com/VOTV-MP/Multivoid/pull/111)), one helper clears a Blueprint's timer ([#105](https://github.com/VOTV-MP/Multivoid/pull/105)), a drill can keep both players fed and rested ([#100](https://github.com/VOTV-MP/Multivoid/pull/100)), a joiner's empty equipment slots the game's own ([#114](https://github.com/VOTV-MP/Multivoid/pull/114)), a knocked-down pinger frees the desk ([#97](https://github.com/VOTV-MP/Multivoid/pull/97)), an ATV's fuel, health, modules, controls and horn the host's ([#89](https://github.com/VOTV-MP/Multivoid/pull/89)), a first aid kit's contents the host's ([#119](https://github.com/VOTV-MP/Multivoid/pull/119)), the drone's hover ([#96](https://github.com/VOTV-MP/Multivoid/pull/96)), leaving during an event ([#124](https://github.com/VOTV-MP/Multivoid/pull/124)), the base computer's short ([#95](https://github.com/VOTV-MP/Multivoid/pull/95)), world sounds ([#104](https://github.com/VOTV-MP/Multivoid/pull/104)), a client's nightmare ([#125](https://github.com/VOTV-MP/Multivoid/pull/125)), the cargo lift ([#118](https://github.com/VOTV-MP/Multivoid/pull/118)), an anchored hook a client takes back through the host ([#112](https://github.com/VOTV-MP/Multivoid/pull/112)), a prop's nametag the host's on every peer ([#113](https://github.com/VOTV-MP/Multivoid/pull/113)), the refiner's cap label ([#106](https://github.com/VOTV-MP/Multivoid/pull/106)), the backrooms trip ([#126](https://github.com/VOTV-MP/Multivoid/pull/126)), a fuse or an upgrade installed from the hand ([#110](https://github.com/VOTV-MP/Multivoid/pull/110)), the black orb ([#127](https://github.com/VOTV-MP/Multivoid/pull/127)), the ambient UFOs ([#128](https://github.com/VOTV-MP/Multivoid/pull/128)), the earth teleport's sky ([#129](https://github.com/VOTV-MP/Multivoid/pull/129)), the robot cleaner ([#130](https://github.com/VOTV-MP/Multivoid/pull/130)), a selftest that ran every tick ([#163](https://github.com/VOTV-MP/Multivoid/pull/163)), the log's date and UTC offset ([#164](https://github.com/VOTV-MP/Multivoid/pull/164)), the woodchipper feed ([#98](https://github.com/VOTV-MP/Multivoid/pull/98)); a walking mannequin every peer rolled and drove by itself, and that froze on anyone's gaze ([#84](https://github.com/VOTV-MP/Multivoid/pull/84)), a remote ATV driver that sits on every screen and a kerfur that rides with it ([#92](https://github.com/VOTV-MP/Multivoid/pull/92)), containers that break, nest and carry photos, a garbage container's contents and a hacksaw's cut ([#93](https://github.com/VOTV-MP/Multivoid/pull/93), [#94](https://github.com/VOTV-MP/Multivoid/pull/94)), an ATV's battery ([#140](https://github.com/VOTV-MP/Multivoid/pull/140)), a dropped can's lid and contents and a held item's state on other screens ([#136](https://github.com/VOTV-MP/Multivoid/pull/136)), a glowstick stuck to a surface or a prop ([#162](https://github.com/VOTV-MP/Multivoid/pull/162)), sleep that sped the world up for players still awake ([#142](https://github.com/VOTV-MP/Multivoid/pull/142)), the crowbar a pry hands back ([#161](https://github.com/VOTV-MP/Multivoid/pull/161)), a prop a player walks into ([#99](https://github.com/VOTV-MP/Multivoid/pull/99)), the signal desk's back plates and a station's door ([#135](https://github.com/VOTV-MP/Multivoid/pull/135)), an extinguisher's foam on every peer and a client's damage that sets the host's runaway off ([#134](https://github.com/VOTV-MP/Multivoid/pull/134)), the sky put back as it was after a backrooms visit ([#171](https://github.com/VOTV-MP/Multivoid/pull/171)), the desk's cursor beep fading with distance ([#182](https://github.com/VOTV-MP/Multivoid/pull/182)), a crouched player's steps at the crouch's pace on every peer ([#168](https://github.com/VOTV-MP/Multivoid/pull/168), [#169](https://github.com/VOTV-MP/Multivoid/pull/169)), a GPU mining rig's slots, GPUs, coolers, points and claim the host's on every peer ([#133](https://github.com/VOTV-MP/Multivoid/pull/133)), a held prop that stays in the hand on every screen ([#174](https://github.com/VOTV-MP/Multivoid/pull/174)), the base's grime kept across a rehost ([#179](https://github.com/VOTV-MP/Multivoid/pull/179)), fallen leaves and a cleaned stain on every peer ([#188](https://github.com/VOTV-MP/Multivoid/pull/188)), the MX robot cleaner ([#196](https://github.com/VOTV-MP/Multivoid/pull/196)), a drive box's drives across a pocket ([#198](https://github.com/VOTV-MP/Multivoid/pull/198)), a dingus found by one player that goes quiet for everyone ([#181](https://github.com/VOTV-MP/Multivoid/pull/181)), a big, mini or carried gas can pouring ([#195](https://github.com/VOTV-MP/Multivoid/pull/195)), the basement's flood ([#178](https://github.com/VOTV-MP/Multivoid/pull/178)), a prop on its side that stops streaming once it rests ([#186](https://github.com/VOTV-MP/Multivoid/pull/186), its first half), an Omega's outfit and its pat seen by every player ([#167](https://github.com/VOTV-MP/Multivoid/pull/167)), a bucket's water, soap and concrete the same for every player ([#187](https://github.com/VOTV-MP/Multivoid/pull/187)), the base's mop bucket among them ([#194](https://github.com/VOTV-MP/Multivoid/pull/194)), a melee hit, the vent knocks and the church bells heard by every player ([#176](https://github.com/VOTV-MP/Multivoid/pull/176), [#177](https://github.com/VOTV-MP/Multivoid/pull/177)), eight small fixes: a call found through the parent classes, a killer lamb, the blue brain cheese, a trigger box, an eid-0 prop, the alarm, a starving player's food and a sleepless player's Insomniac ([#199](https://github.com/VOTV-MP/Multivoid/pull/199), [#206](https://github.com/VOTV-MP/Multivoid/pull/206), [#207](https://github.com/VOTV-MP/Multivoid/pull/207), [#208](https://github.com/VOTV-MP/Multivoid/pull/208), [#215](https://github.com/VOTV-MP/Multivoid/pull/215), [#216](https://github.com/VOTV-MP/Multivoid/pull/216), [#223](https://github.com/VOTV-MP/Multivoid/pull/223), [#225](https://github.com/VOTV-MP/Multivoid/pull/225)); a wall, a nail and a poster that only the player who built them had, the super axe's nail and the base poster among them ([#90](https://github.com/VOTV-MP/Multivoid/pull/90), [#197](https://github.com/VOTV-MP/Multivoid/pull/197)); a held item's subclass counted as the item to the host's judges, the rapid RPG and duct tape at the ATV among them ([#202](https://github.com/VOTV-MP/Multivoid/pull/202)); duct tape that repairs a burst pipe like the toolbox ([#205](https://github.com/VOTV-MP/Multivoid/pull/205)); a client's raw patty, sausage or dough converted on the host ([#209](https://github.com/VOTV-MP/Multivoid/pull/209)); the lantern prank's notepad run on the host for any player ([#233](https://github.com/VOTV-MP/Multivoid/pull/233)), the stolen radio tower the host's on every peer ([#132](https://github.com/VOTV-MP/Multivoid/pull/132)), the signal desk's dials turned by one player at a time ([#138](https://github.com/VOTV-MP/Multivoid/pull/138)), a denied drive take's drive reaped on every peer ([#211](https://github.com/VOTV-MP/Multivoid/pull/211)), a client's roaches only those its own cap allows and its hungry burger look ([#213](https://github.com/VOTV-MP/Multivoid/pull/213), [#226](https://github.com/VOTV-MP/Multivoid/pull/226)), a placed radio, a TV and an ATV's radio playing one track on every peer ([#101](https://github.com/VOTV-MP/Multivoid/pull/101)), a portable generator's fuel and switch the host's on every peer, any gas can's pour included ([#141](https://github.com/VOTV-MP/Multivoid/pull/141), [#195](https://github.com/VOTV-MP/Multivoid/pull/195)), a bleeding body's blood marks drawn on every peer ([#175](https://github.com/VOTV-MP/Multivoid/pull/175)), a black fog that came on the host alone ([#165](https://github.com/VOTV-MP/Multivoid/pull/165)), the picnic's warp arrows and the branches a joiner ended ([#228](https://github.com/VOTV-MP/Multivoid/pull/228)), a second sack on a client's drone ([#166](https://github.com/VOTV-MP/Multivoid/pull/166)), a client's crop harvest and a white mushroom every client sees ([#115](https://github.com/VOTV-MP/Multivoid/pull/115), [#107](https://github.com/VOTV-MP/Multivoid/pull/107)), a client's scoop of a trash pile asked of the host ([#248](https://github.com/VOTV-MP/Multivoid/pull/248)), the garage Soltomia on every screen ([#238](https://github.com/VOTV-MP/Multivoid/pull/238)), a light's or the hot plate's switch on every screen ([#249](https://github.com/VOTV-MP/Multivoid/pull/249)), the world's events seen by every player: the host-only events, the obelisk, the tower's Ariral ship, the flyovers, the Thunder Wisp and the TriFO, the siren post, the wanderers, a dropped gun's box, a puppet's gravity gun, the scrub's squelch ([#230](https://github.com/VOTV-MP/Multivoid/pull/230), [#232](https://github.com/VOTV-MP/Multivoid/pull/232), [#235](https://github.com/VOTV-MP/Multivoid/pull/235), [#236](https://github.com/VOTV-MP/Multivoid/pull/236), [#239](https://github.com/VOTV-MP/Multivoid/pull/239), [#240](https://github.com/VOTV-MP/Multivoid/pull/240), [#243](https://github.com/VOTV-MP/Multivoid/pull/243), [#244](https://github.com/VOTV-MP/Multivoid/pull/244), [#245](https://github.com/VOTV-MP/Multivoid/pull/245), [#246](https://github.com/VOTV-MP/Multivoid/pull/246)); a laid garden hose that stood on its layer's copy alone, brought over from Watchers of the Void ([#91](https://github.com/VOTV-MP/Multivoid/pull/91)); a butter churn and a smoke alarm that each player's game ran on its own ([#250](https://github.com/VOTV-MP/Multivoid/pull/250)); a metal detector whose beep and pulse only its holder had ([#292](https://github.com/VOTV-MP/Multivoid/pull/292), its detector half); a monster's or a body's blood and a poo's splat that each peer drew on its own ([#259](https://github.com/VOTV-MP/Multivoid/pull/259), [#269](https://github.com/VOTV-MP/Multivoid/pull/269)) | 171 commits · unreleased |
| [**ElvardFIC**](https://github.com/ElvardFIC) and [**AquaFishhh**](https://github.com/AquaFishhh) | code | The shape of the food lane, from Watchers of the Void: the host as a food's one author, a client's bite as an intent ([#76](https://github.com/VOTV-MP/Multivoid/pull/76)) | food lane |
| [**petmav**](https://github.com/petmav) | code | The joiner's stutter after its loading screen ([#157](https://github.com/VOTV-MP/Multivoid/pull/157)), the reason a saved signal or a deck selection was refused, and a traffic census by message kind ([#158](https://github.com/VOTV-MP/Multivoid/pull/158)), the player cap raised past four and the master's lobby seats ([#152](https://github.com/VOTV-MP/Multivoid/pull/152)), a host rule for slower hunger in larger groups ([#154](https://github.com/VOTV-MP/Multivoid/pull/154)), host and player cheat panels in the F1 menu ([#146](https://github.com/VOTV-MP/Multivoid/pull/146)), a dropped prop and a runaway extinguisher at rest alike ([#156](https://github.com/VOTV-MP/Multivoid/pull/156)), an oven's repair steps, an ATV's wheels and a pried board ([#150](https://github.com/VOTV-MP/Multivoid/pull/150)) | 15 commits · unreleased |
| **Moddy** (Discord) | review · design | The architecture and documentation reviews that became the UE4SS move and the repository cleanup; design published for [Relay](https://github.com/modestimpala/Relay) ([Thunderstore](https://thunderstore.io/c/voices-of-the-void/p/Moddy/Relay/)), Moddy's Blueprint networking API for VOTV: the watch surface, readable join reasons and stable codes, host-edge protections, save records as spawn payloads, the hook-override note | b122 · b143 · b160 · b161 |
| **SentientYeet** | review | The substrate critique that re-opened the loader decision | b143 |
| **Violet** (Discord) | report | ~9 FPS for a friend joining on Linux — five separate defects behind it | b134 |
| **decodinatorX** ([#5](https://github.com/VOTV-MP/Multivoid/issues/5)) | report | Couldn't type `sv.request` at the SAT console — `T` kept opening chat | b133 |
| **gediao** (Discord) | report | The b125 host-log pack, with huoyan1231 | b134 |
| **doctaaaaa** | report | A ten-item field pack on the released build; four landed on open work, the floppy-disc pair root-caused | b150 · root-caused, unreleased |
| **SirWilliam** (Discord) | report | Rejoining a session requires fully relaunching the game | fixed, unreleased |
| **thewittyrobin** | report | Doors that never open for the other peer, twice ([#17](https://github.com/VOTV-MP/Multivoid/pull/17), [#18](https://github.com/VOTV-MP/Multivoid/pull/18)) — one real defect, root-caused | root-caused, unreleased |

Prior art this project learned from, with thanks:

| Project | What it gave Multivoid |
|--|--|
| [MTA:SA](https://github.com/multitheftauto/mtasa-blue) (GPLv3, vendored read-only) | The architectural precedent: the parallel class hierarchy, per-element syncers, the keysync shape, host-authoritative AI. Multivoid follows MTA's shapes deliberately; no MTA code is copied. |
| [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) (MIT) | The UE4 modding substrate this project stands on: its reflection algorithms are ported with attribution in the source, it is the everyday development tool, and it is the loader the shipping mod runs under. The mod imports nothing from it. |
| [MinHook](https://github.com/TsudaKageyu/minhook) (MIT) | The x64 trampoline hooking engine (vendored). |
| **VoidTogether** | The first multiplayer attempt for VOTV, useful to read while designing this one. No VoidTogether code is in Multivoid; two ideas came from studying it and are cited in the source where they are used (the nickname sanitizer, the nameplate styling comparison). |
| [Dear ImGui](https://github.com/ocornut/imgui) (MIT), [GameNetworkingSockets](https://github.com/ValveSoftware/GameNetworkingSockets) (BSD), [Opus](https://opus-codec.org/) (BSD), [FreeType](https://freetype.org/) (FTL), [miniaudio](https://miniaud.io/) (MIT/public domain) | Vendored libraries: UI, transport, voice, text rendering, audio. |

## Legal

This is a **hook-only mod**: its code contains **no Voices of the Void code or assets**. You must
own a legitimate copy of the game to use it. The repository is licensed under the
**MIT License** (see `LICENSE`); the full license texts of every statically linked or embedded
component ship in [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md), inside the release zip as
well. The optional starter-skin pak bundled with releases (`scientists.pak`) is a community
conversion of third-party game assets and is **not** covered by the MIT license. Unaffiliated with
the VOTV authors.

---

### A note from the author

This project is a free labour of love. I discovered VOTV in 2023 and played it
for weeks relentlessly, and I've been coming back every year since to explore
its new features. Every one of those runs was a great solo experience — and
eventually I wanted to share it with someone in multiplayer.

Let me be upfront: I'm not a programmer. Or rather, I am one — just with far
less baggage than a project of this magnitude demands. My roles here are
coordinator, director, tester, and architect.

I've always been into modding. My first mods were for GTA:SA when I was 10 or
11 — simple things like new objects on the map. Later I ran a SA-MP server with
my own gamemode, and a few Minecraft servers, and along the way I picked up how
it all actually works underneath. At some point I got into assembly-level mods
with Cheat Engine and learned a few things there — what opcodes are, how memory
scanning works, and so on — and made basic mods for some old games that way.

I never went especially deep, but that experience turned out to be useful
enough when I decided to build this project with Fable-5.

Going in, I already knew about projects like SA-MP and MTA, so I had somewhere
to pull principles and methodology from — and I did. Today's AI tools are
genuinely something, and combining them with IDA 9 over MCP, a proper
methodology, and agents analyzing Kismet bytecode gave me the dev environment
and the virtual team I needed.

To anyone hating on AI or AI-produced code: if you used AI for programming and
got garbage results, it means either your process is the problem or your tool
is a cheap one. Get a better tool, try a better methodology, and always
document your progress. Not just progress — document everything, every session.
And document it properly.

---

<sub>Multivoid is alpha software. Back up your saves before testing. Bug reports welcome.</sub>
