<!--
  MAINTENANCE (single-owner rule):
  This file is the ONE owner of install/update/uninstall instructions. Every other
  surface (README quickstart, release-page Install blocks, the website Download
  section) links here and must NOT restate steps beyond one sentence.
  - NO per-build data: no build numbers, no hashes, no release-specific facts.
    Those live on the release page. CI enforces this (ledger_lint INSTALL checks:
    a literal multivoid-<target>-<digits>.dll or a 40/64-hex string fails the lint).
  - The ONE living version literal is the game target below; it changes only on a
    game retarget (see docs/versioning.md).
  - The manual-lane mod-folder path and the upgrade-from-standalone rule are
    anchor phrases shared with the release-body template
    (.github/ci/ledger_lib.ps1); the lint asserts they appear here word for word.
    Reword them only together.
  - The dev-build/tester DISCLAIMER below is owned HERE too. README and the website Download section carry a one-line
    pointer, never a copy. It deliberately names no build number or hash, so it
    stays lint-clean if a release body ever quotes it.
-->

# Installing Multivoid

> **DISCLAIMER — there is no stable release yet.** Every build is a dev build,
> and everyone playing one is a tester.
>
> Expect bugs. The mod has cleared a lot of milestones and already does a great
> deal, but it is far from finished and some game systems are untouched
> entirely.
>
> If something breaks, a report genuinely helps: open Settings > Multiplayer: Help > Report a bug,
> describe what you were doing and press Save report. It writes a zip file in
> the `multivoid_reports` folder beside the game's executable; open it to see
> what is inside, then attach it to a GitHub issue. Other players' addresses,
> player ids and your Windows user folder are replaced by placeholders. Testers
> who send good reports get credited, permanently.

Multivoid is a co-op mod for **Voices of the Void**. It does not modify any
game files. It ships as **one zip** that every route below installs -- the
Thunderstore listing serves that same file -- and the mod runs as a
[UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) mod folder that is deleted to
uninstall.

## What you need

- **Voices of the Void 0.9.0n** (each mod build targets one game version; the
  release page and the main menu both show the pair).
- A mod manager -- [r2modman](https://thunderstore.io/c/voices-of-the-void/) or
  the Thunderstore Mod Manager. Every route below except the last one uses it,
  and it installs the loader for you.
- Nothing else, if you install from the Thunderstore listing. For the other two
  routes you also want the one `Pelmentor-Multivoid-<version>.zip` from the
  newest entry on the
  [Releases page](https://github.com/VOTV-MP/Multivoid/releases).

## Install from Thunderstore (recommended)

This is the way in. The manager installs the loader, keeps the mod updated, and
never touches your game folder by hand.

1. Install [r2modman](https://thunderstore.io/c/voices-of-the-void/) (or the
   Thunderstore Mod Manager) and select Voices of the Void.
2. Find **Multivoid** in the manager's browser and install it — or open the
   [listing](https://thunderstore.io/c/voices-of-the-void/p/Pelmentor/Multivoid/)
   and use its Install button, which hands the package to your manager.
3. Launch the game **through the manager**. It sets up the loader
   (unreal-shimloader + UE4SS) by itself; there is nothing else to configure.

## Install a downloaded zip through the manager

Same manager, same result, one extra step -- use this when you want a build that
is newer than the listing, since dev builds land on the Releases page first.

1. Download the one `Pelmentor-Multivoid-<version>.zip` from the
   [Releases page](https://github.com/VOTV-MP/Multivoid/releases).
2. In r2modman, open **Settings** and click **Import local mod**, then pick the
   zip. (It is on the Settings screen itself -- there is a search box at the top
   if you do not spot it; type "import".)
3. Launch the game **through the manager**, as above.

You do not need a Thunderstore account for this, and the zip is the same file
the listing serves.

## Install by hand (LEAST PREFERRED)

Only if you keep your game folder entirely under your own control. It is listed
last for a reason: it is the only route where **you** install and maintain the
loader, and the manager route above takes the very same zip. If you are here
because you did not want a mod manager -- the import step above needs no account
and no listing, and it is shorter than what follows.

1. Install **UE4SS** into the game. Download the
   [unreal_shimloader package](https://thunderstore.io/c/voices-of-the-void/p/Thunderstore/unreal_shimloader/)
   and copy the contents of the `UE4SS\` folder **inside that zip** next to
   `VotV-Win64-Shipping.exe` (the game folder
   `WindowsNoEditor\VotV\Binaries\Win64`), so that `UE4SS.dll` and `dwmapi.dll`
   end up beside the executable.

   Copy only what is inside `UE4SS\`. The zip also has a `dwmapi.dll` at its
   top level -- that one belongs to the mod manager, and you do not want it.

   > **Why that download and not UE4SS's own release page (measured).** Two UE4SS builds are in circulation, and on Voices of the
   > Void they are not equally fast. The v3.0.1 release on GitHub was built in
   > February 2024; the build carried by the package above is from May 2026.
   > On one dev machine, changing nothing but `UE4SS.dll` took the in-game
   > frame rate from **70 to 118 fps**. That is a measurement on one machine,
   > not a promise about yours -- but it is why Multivoid pins the newer build,
   > and it is the same build the mod manager route above installs for you.
2. Unzip the Multivoid zip. Copy the **contents** of its `mod\` folder into
   `WindowsNoEditor\VotV\Binaries\Win64\Mods\Multivoid`
   inside your game install -- so that the file
   `...\Mods\Multivoid\dlls\main.dll` exists.
   That folder holds `dlls\main.dll.sig`, the release signature: without it the game reports
   the build as unsigned.
3. If the zip has a `pak\` folder (the player-model skins), copy its **contents**
   into `WindowsNoEditor\VotV\Content\Paks\LogicMods\multivoid`
   (create the folder if it does not exist). Without this step other players'
   scientist models fall back to the stock body on your screen.
4. Start the game. The main menu now has a **Join a game** entry and shows the
   Multivoid version -- that is how you know the mod loaded.

## Linux (Steam Proton)

The game runs under Proton with Multivoid installed either way above. Wine prefers its own
built-in `dwmapi.dll` over the one UE4SS puts beside the game, so tell it to load the
native one first. In Steam: the game's Properties, Launch Options:

```
WINEDLLOVERRIDES="dwmapi.dll,main.dll,UE4SS=n,b" %command%
```

The names do not change between Multivoid builds, so this line survives updates. Players
reported it working in [#4](https://github.com/VOTV-MP/Multivoid/issues/4). The mod's screens
are the game's own widgets, so they draw on whatever the game renders with, DirectX 11,
DirectX 12 or Vulkan `[?]`; if the chat, the name tags or another part of the mod's screen are
missing, tell us in an issue.

## Upgrading from an old (pre-mod-folder) install

Older Multivoid builds were two DLLs sitting next to the game's executable.
The new build **refuses to start** beside them and shows a removal dialog, so
finish the upgrade first: delete the old `multivoid-*.dll` and `xinput1_3.dll`
from the folder that contains `VotV-Win64-Shipping.exe`, then install normally.

## Updating

- Mod manager: update (or re-import) the new zip; the manager replaces the old
  version.
- Manual: overwrite the `Mods\Multivoid` folder with the new zip's `mod\`
  contents.
- Your settings, your hosted server's folder with its bans and rights, your player key
  and your players' saved inventories are kept beside the game's saves, not in the mod's
  folder, so an update or a reinstall leaves them `[?]` (see [Your files](#your-files)).
- Coming from a build that kept your settings in `Mods\Multivoid`: read that release's
  notes before you update. A mod manager replaces the folder, and a file that is gone
  before the new build first starts cannot be copied.
- Host and joiners must run the **same build** — the game refuses a mismatched
  join with a popup telling you which side is older.

## Playing

- **Host**: in the main menu choose Start game, pick a save, then **Host this game
  (multiplayer)**. Your world and save are the session's single source of truth.
- **Join**: in the main menu choose **Join a game**, then a server of the list, **Join by code**,
  or **Join by IP** with the host's address (an Open port game; see the README's Play section).

## Uninstall

- Mod manager: uninstall Multivoid in the manager.
- Manual: delete the `Mods\Multivoid` folder. The game boots completely stock
  without it (UE4SS may remain; it does nothing on its own).

Uninstalling leaves your settings, bans, rights and player key: they are beside the game's
saves (see [Your files](#your-files)). What the `Mods\Multivoid` folder holds goes with it (under
a mod manager, the same folder inside the manager's profile).

For a full clean sweep, also delete the mod's diagnostics next to the
executable unless noted (all optional — they only store logs and reports):
`multivoid.log`, `multivoid.prev.log`, `multivoid-loaded.txt`, `multivoid-compat-report.txt`, the
folder `multivoid_reports` (your saved bug reports), the folder `multivoid_locale` if you made
one (your translations), the skin-pak folder
`VotV\Content\Paks\LogicMods\multivoid` if you created one, and, from early builds that kept
them there, the files `multivoid.ini`, `multivoid.ini.example`, `multivoid-players.txt`,
`multivoid_thanks.txt`, `multivoid-banlist.txt` and the folders `multivoid_servers` and
`coop_players` (this build does not read them; the log names each once), and a folder
`%LOCALAPPDATA%\Multivoid` (this build does not read it).

## Your files

What the mod keeps is in two places.

**Beside the game's saves**, in `%LOCALAPPDATA%\VotV\Saved\SaveGames\multivoid`, one set for your
Windows account, whichever install you play `[?]`: your settings (`multivoid.ini`, with
`multivoid.ini.example` beside it), your hosted servers under `multivoid_servers` (each with its
bans, mutes, rights and action log), the players you have seen (`multivoid-players.txt`), your
answers about what servers offer to download (`content_servers.txt`), your
[player key](#your-player-key) and your players' saved inventories (`coop_players`).

**In the `Mods\Multivoid` folder**: downloaded custom content (`content`), skin pictures
(`skin_thumbs`), `multivoid_thanks.txt`, and what an earlier build left there. The first start
copies the settings, seen players, download answers and server folders from there to beside the
saves, leaves the old ones as they were, and notes what it copied in `adopted.txt` `[?]`. (The key
and the inventories are moved, not copied.) If a second install's files differ from the ones
beside the saves, those beside the saves are used and the game says so `[?]`.

- If the game cannot make or write the folder beside your saves, it says so at the menu and uses
  the mod's folder for what it could not put there `[?]`. What it names there may be the only
  copy, so keep it.
- **Do not send this folder to anyone**, nor a `SaveGames` folder with it inside: it holds your
  lobby password, the addresses of players, your bans and your key. To share a world, send the one
  `.sav` file.
- A `multivoid.ini` you paste in or replace is in force: nickname, port, lobby password and the
  rest. The rights in a server folder that was not made on this PC are not in force until you say so
  when the game asks, and until then "Let players use cheats" gives nobody anything on that server.
  Bans and mutes stay in force either way `[?]`.

## Your player key

Your identity is one key file, `%LOCALAPPDATA%\VotV\Saved\SaveGames\multivoid\multivoid_identity.key`:
in the game's saves folder, outside the mod's. Updating, reinstalling and uninstalling the mod leave
it, and only your Windows account can read it. The same `multivoid` folder holds, in `coop_players`,
what the players you hosted carried, one folder per save.

**To get a new identity, close the game and delete the key file alone**, never the folder: a later
start then makes a new key, and hosts no longer give you your inventory back `[?]`. If an earlier
build's key file is still in the mod's folder, delete it too, or it is taken again `[?]`.

Deleting the whole `multivoid` folder costs far more: your settings, your bans and mutes, your
rights files and action log, the players you have seen, your download answers, your key and the
inventories of everyone you hosted. Only a copy of an old file still in the mod's folder could
bring any of it back. `[?]` (This section is not yet proven through a mod manager's update in a
running game.)

- The file is sealed to the Windows install that made it. A copy sent or carried to another PC gives
  nobody your identity: it is set aside there (renamed `multivoid_identity.key.foreign-<time>`) and
  that PC makes a new one. Reinstalling Windows, a new PC or a new Wine prefix does the same. Proton
  9.0 gives each new prefix its own machine id, so this holds between Proton installs too (a prefix
  made by an older Proton was not checked) `[?]`. The seal does not stop a program already running on
  this PC as you.
- A key file that is not sealed (an earlier build's, or one made while the PC's id could not be read)
  is taken from the saves folder only when it names this PC; any other one there is set aside the same
  way.
- One Windows account is one player unless the launch parameter below names a second: two installs on one
  account use the one key beside the saves,
  which the first one started brought along; a different key in the other install's mod folder stays
  there unused. A second account is a second player, and so is a game started with the launch parameter
  `-multivoid-player=<name>` (1 to 16 Latin letters and digits; a mod manager has launch parameters in
  its settings): its key, settings, bans, rights and stored inventories (`coop_players`) stand in
  `multivoid\player-<name>`, start new (the nickname too) and take nothing from the first player's. The saves
  are shared; what guests carried is kept per player who hosts. Where two accounts share one mod folder and
  Windows will not say whose an older key there is, the second account gets one key of its own and keeps
  it `[?]`. An older key that opens at a later start and is not known to be another account's comes back,
  and the key used meanwhile is kept beside it as `multivoid_identity.key.provisional-<time>` `[?]`.
- The first start moves a key an earlier build left in `Mods\Multivoid` there and removes the old
  file, and every later start removes a copy of the same key found there again. It moves the stored
  inventories of each save that exists the same way; see [players.md](players.md) for what happens
  when both places hold some.
- Deleting the saves folder, or pasting another one over it, loses the key and the inventories with it.
  The backup a host takes of the saves folder holds no key.
- A file that is not a readable key is set aside the same way and a new one made. If the file cannot
  be opened when the game starts (another program holds it), that run uses a temporary identity, the
  menu says so, and nothing is written over the file. The menu also says when a new key could not be
  saved.
- A `multivoid_identity.key` left beside the executable by an early build is read no more (the log
  names it once); you can delete it.

## Troubleshooting

- **"Multivoid — old install found" dialog** — leftovers of a pre-mod-folder
  install are still next to the game's executable. Follow
  [Upgrading](#upgrading-from-an-old-pre-mod-folder-install).
- **"Multivoid is installed twice" dialog** — two copies of the mod folder are
  installed (for example one via the manager and one by hand). Remove one,
  restart the game.
- **Version-mismatch popup when joining** — host and client run different
  builds. Whoever is older updates (see [Updating](#updating)).
- **No Join a game entry in the main menu** — the mod did not load. Manager
  lane: make sure you launched through the manager. Manual lane: check that
  `...\Mods\Multivoid\dlls\main.dll` exists and that UE4SS is installed next to
  `VotV-Win64-Shipping.exe`.
- **Modded game refuses to start under the manager** — a leftover
  `xinput1_3.dll` next to the game's executable makes the manager's loader
  abort. Delete it (see [Upgrading](#upgrading-from-an-old-pre-mod-folder-install)).
- **Slow, or something breaks, with other mods installed** — Multivoid is not tested with other mods. When you host or
  join, the game names them in a popup, once for each set of mods and versions; try without them first.
- Still stuck? Open a [GitHub issue](https://github.com/VOTV-MP/Multivoid/issues/new) with the zip from Settings > Multiplayer: Help > Report a bug.
