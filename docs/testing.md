# Testing

## Purpose

How to run the test rig, what it can stage, and the gates a push and a release run. The rig is two
to four copies of the game on one machine, driven by one launcher and judged by their logs.

## How it works

### The rig

Four copies of the game live beside the repository, each with its own saved games and logs: a
host, two clients and a fourth kept for development. A deploy step copies the built DLL into every
copy's mod folder, skipping a copy whose bytes already match; a separate one-time step installs the
pinned UE4SS loader into a copy, verifying its
hash. Nothing in a game copy is tracked.

### The launcher

One launcher deploys and launches peers and runs scenarios. `host`, `client`, `client2` and
`client3` launch one peer each for playing; `kill` stops every game process. Every step
prints a line as it happens, and the game is launched detached so the launcher never holds its
pipes.

The smoke is the standing regression check. It deploys, launches the host windowed, waits for it to bind its port, launches a client, samples
every process's memory on an interval, kills everything if a peer crosses the memory threshold,
tails both logs, kills both peers, and passes only if both were alive at the last sample. Its own
verdict is liveness and memory; feature verdicts are read from the logs. `smoke4` runs a host and
three clients with a staggered connect and proves the host relay end to end by finding, in each
client's log, a puppet spawned for another client.

The other subcommands stage one scenario each:

| Area | Subcommands |
|---|---|
| joins and the world | `joinchurn`, `reloadchurn`, `menutravel`, `wirewindow`, `fogprobe`, `hs_drill`, `gracefulexit`, `authdrill` |
| players, entities and props | `npctest`, `death`, `ragdollshot`, `ragdollspawn`, `puppetshot`, `walkgrab`, `clumpvis`, `navprobe` |
| devices and races | `lightgroup`, `ctakeprobe`, `ctakerace` |
| screens and captures | `browser`, `nativeui`, `scoreshot`, `hudtint`, `chathistory`, `chatseed` |
| variants of the smoke | `smoke_phystele`, `smoke_i18n` |

`--config chat_drill=native --config drill_cursor=1 --client-config voice.enabled=1 --client-config voice_nomic_drill=1` plays the
chat in a two-player smoke: keys, Escape, focus, scrolling, fading, cost and a dialog over the open bar, and on the client its
join seed and its missing microphone. Four must-fail switches run after the checks, in the same launch: the paging keys, the
bar giving way to a dialog, the two-rows-a-tick limit, and the open bar holding the lines' time.

`smoke --observer --rejoin --rejoin-marker "mute-drill: REJOIN A" --rejoin-env VOTVCOOP_MUTE_DRILL_LIFE=2` with
`mute_drill=on`, `drill_cursor=1` and push-to-talk on the test tone runs the mute drill on three games: a client muted,
judged at both gates and on its own screen, a late joiner, the muted client's rejoin, the commands and the Players page
lifting and setting mutes, and the permission to hide one's nameplate. `mute_drill_red=gate` and `=plate` (two games)
must fail in its first leg; `mute_drill=picture` shoots its screens. Its verdict is `rig: VERDICT mute-drill`.

`printer_model_drill=late` and `=noyes` (`smoke --host-fresh`, the world rule `customContent=1`, `content.custom=ask` and
`content.keep=off` on the guest, `drill_cursor=1` there for `noyes`) judge what a guest is told about content the host adds or
it declined; their arms and reds are in [props-printer.md](props-printer.md). Its verdict is `rig: VERDICT
printer-model-drill`.

`echo_drill=1` on both peers of a two-player smoke, with `noise_drill_wav` naming a file of speech, judges echo cancellation:
the filter alone on made echoes, the tap on the game's mix, and the wiring, where the host's microphone is the mix itself 60 ms
late. It also has the host speak over the echo, and its voice must be sent `[?]`. Neither peer opens a capture device. The
host's window need not be in front and nothing is heard: the drill reads the mix and blanks what goes to the device, to
the end of the process `[?]`. `echo_wire_off=1` on the host is its red and must fail. Its verdict is `rig: VERDICT
echo`.

`toy_voice_drill=1` on all three peers of a `smoke --clients 2 --host-fresh` run, with the second guest leaving and rejoining,
judges the repeater toy's voice: a recording and a stream heard by everyone at the toy, what mutes, a toy's end and a player
leaving cut, what is refused, and the host left alone with its own. No peer opens a capture device and every peer blanks its
output; it needs `voice.test_tone=1`, `voice.through_game=1` and `noise_drill_wav` naming at least 4 s of speech `[V]`.
`toy_voice_mute_off=1` with `toy_voice_person_off=1` is its red and must fail. Its verdict is `rig: VERDICT toy-voice`. The run
line is in `coop/dev/toy_voice_drill.h`.

`desk_blast_drill=1` on all three peers of a `smoke --host-fresh --clients 2` run, with the world rule
`enableColdSwapUpgrades` left on, judges the blasts of a desk that is on: one guest presses, uses, drops and throws modules at
the desk's slots and lets one go that the host then puts before a slot, takes up and puts there again, and each step counts the blasts on
every peer and the modules `[V]`. `desk_blast_off=1` on the guests with `desk_touch_off=1` on the host is one red (it fails `[V]`), `module_hand_keep=1` on the
host the other, which must fail too `[?]`. Its verdict is `rig: VERDICT desk-blast`.

`physmods_drill`, the modules drill, runs with `new_game_rules=enableColdSwapUpgrades=0`: a fresh game's desk is on, and with
the game's default a module put into it blasts and comes back.

`photo_album_drill=1` on all three peers of a `smoke --clients 2 --host-fresh` run, with the second guest leaving and
rejoining, judges the laptop's shared photo album ([photos.md](photos.md)): two photographs at once, a print at the fax,
a photograph deleted before it reaches anyone, what a rejoining guest is owed, a picture whose header is not the
encoder's, and the host alone again `[V]`. The reds, each of which must fail, are
`album_numbers_off` (every peer), `album_print_off`, `album_fax_off` and `album_order_off` (the guests),
`album_join_off` and `album_header_off` (the host). Its verdict is `rig: VERDICT photo-album`. The run line is in
`coop/dev/photo_album_drill.h`.

`ctakerace` is the shape a concurrency test takes here: the host and a client both walk to the
same container and take the same item at one GO barrier (a future-timestamp sentinel file, which
gives sub-millisecond simultaneity on one machine); each peer counts the item afterwards and the
launcher sums across peers, so one is correct, two is a duplicate and zero is a loss. Its
`control` mode, where only the host takes, must sum to one before a race result is trusted.

### The in-game harness

The harness ships inside the DLL (`harness/`). At load it reads a scenario from a file beside the
mod or from the environment, and the scenario selects a code path that posts engine actions onto
the game thread: `play` loads a save and idles, `load:<slot>` loads a named slot, `none` launches
with no automation. Environment variables override the ini for one launch (role, port, peer,
nickname, spawn pose), which is how the launcher configures a peer without editing files. Each
scenario is one file under `harness/autotest/`, armed by its own environment gate. A scenario
drives the engine through reflected function calls and walks a bot by asking the game for a path
to a target, never through synthesised input.

### Logs and assertions

Every copy writes a levelled, timestamped `multivoid.log` beside the mod, and a scenario's verdict
is a line in it. One log assertion checks the pile carry-and-throw loop against thirteen
invariants across both peers' logs and prints a verdict table; a capture step
grabs a game window from outside the process for the screenshot scenarios.

### Walking mannequin gaze

Set `[dev] mannequin_drill=walker` on the host, the hunted client and the observer (a second client,
slot 2: the rig's `--observer`), and run it with the client's rejoin. The host's save starts at the
KPP gate, out of every walker spawn point's range; the observer walks there before walker B is born.

Step 9 runs after step 4's release. The hunted client steps to within 150 m of walker B so the walker
hunts it, and the host and observer are placed beside it. The first stop starts from a walking walker
and is the observer's gaze alone. Then the target and the observer both watch and the target turns
away, and then the host watches and the observer turns away: each of these two stops must hold 25 s,
past the walker's own 10-20 s `timer_saw`, which keeps it frozen after any sight. A stop is `looking`
with the host's walker within 30 cm of where it stopped. Last, everyone looks away and the walker must
walk again, and the host and the observer go back to the KPP gate.

The red `mannequin_drill=no_other_viewer` (the host counts only the hunted player's look) fails the
first stop `[?]`.

### The gates a push runs

Every push and pull request runs the source gates, which need no compiler and take about ten
seconds (`.github/workflows/repo-gates.yml`): the config registry, the peer-slot generation, the
master contact (nothing tells an outside server where a player is unasked), the reliable-kind
routing (every wire kind reaches a receiver or says why not), the MinHook free-call rule, the GC
pin ownership.

The Windows build is run by hand (Actions -> **build** -> Run workflow), because a twenty-minute
runner on every push buys little the source gates do not already cover. It checks out the
requested source, initialises only the third-party submodules, re-runs those same gates, then
restores the pinned dependency cache, builds Release, runs the zero-import ABI gate on the built
DLL, packages and verifies the mod zip, and uploads the artifacts. A second workflow gates the repository itself: the public-leak gate, the
commit-message check over every commit since the checker was added, and the public-prose gate,
each preceded by a drill that proves the gate can fail.

A release is a tag: the release workflow judges the tag against the ledger, refuses early on a
stale fingerprint, rebuilds the tagged source without caches, and publishes the zip with its
checksum ([release.md](release.md)).

## Known limits

| Limit | Evidence |
|---|---|
| The rig stages what a scenario scripts: a bot walks to a chosen target and performs the scripted action. Nobody plays the game freely, so a mechanic's feel and anything visual are judged by a person | `[V]` `harness/autotest/` |
| A race is staged only where a scenario provides a barrier; the container take is the one that has it, other concurrent interactions have no scenario yet | `[V]` `harness/autotest/` (the `ctakerace` scenario) |
| The smoke's own verdict is liveness and memory; a regression that keeps both peers alive passes it unless a feature assertion reads the logs | `[V]` by design |
| No structured report; a verdict is a line in a log | `[V]` |

## Code map

| Concept | Files |
|---|---|
| the in-game harness | `harness/harness`, `harness/session_runtime`, `harness/session_selftests`, `harness/autotest`, `harness/autotest_dispatch`, `harness/autotest/`, `harness/sdk_check`, `harness/screenshot` |
| the gates | `.github/ci/abi_gate.py`, `.github/ci/public_prose_gate.py`, `.github/ci/public_leak_gate.py`, `.github/ci/commit_msg_check.py`, `.github/workflows/build-core.yml`, `.github/workflows/repo-gates.yml`, `.github/workflows/release-core.yml` |
