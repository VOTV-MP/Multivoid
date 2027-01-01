# Multivoid documentation

Multivoid adds co-op multiplayer to *Voices of the Void*, a single-player Unreal Engine 4.27 game,
without modifying a single original game file. These pages describe what the mod is, what it
syncs, how it works, and how to work on it. Pick a lane; nobody reads this tree top to bottom. The
maintainer's working notes live outside the repository; what is here is the current state of the
mod and the rules for changing it.

## I just want to play it

| | |
|---|---|
| [install.md](install.md) | Install, update, uninstall. The single owner of that text; the README and every release only link here |
| [rules.md](rules.md) | Who decides what: the server rules the host sets, the host's own settings, your player choices and your own machine, and what a joiner sees |
| [../SECURITY.md](../SECURITY.md) | What the mod does and does not protect, and how to report a vulnerability. Read the "what does not hold" part before hosting for strangers |
| [../README.md](../README.md) | The front page: what works today, where to get builds, who contributed |
| [credits.md](credits.md) | Every outside code contribution, report and review that changed the mod, and what shipped from it; each code contributor's story is a page in [credits-code/](credits-code/) |
| [credits-reports.md](credits-reports.md) | The full write-ups of the outside reports and reviews: what each one turned out to be, and what shipped |

## I want to understand it, or help

Start here, in this order:

| | |
|---|---|
| [architecture.md](architecture.md) | The one read: the layers, who owns which state, how bytes move, how peers and entities are named, and how a join works |
| [scope.md](scope.md) | What is and is not replicated. This one is law: anything not listed is deliberately not synced |
| [devs-gauntlet.md](devs-gauntlet.md) | The game developers' public statement on why multiplayer mods fail, and the answer to each claim. It is the bar this project builds to |
| [feasibility.md](feasibility.md) | Whether this is possible at all, answered with measurements |
| [roadmap.md](roadmap.md) | Where it is going in the long run |
| [../CONTRIBUTING.md](../CONTRIBUTING.md) | The rules a change must respect, and the shape a commit and a doc must have |

Then, if you are going to touch code:

| | |
|---|---|
| [re-workflow.md](re-workflow.md) | How this project reverse-engineers the game: reflection first, then a disassembler, then UE4SS as a probe. The probes do not ship; UE4SS ships only as the loader |
| [testing.md](testing.md) | The test rig, the launcher and its scenarios, the in-game harness, and the gates a push runs |
| [release.md](release.md) | How a build becomes a release, and the gates it must pass |
| [versioning.md](versioning.md) | The version pair two peers must match, the files a game update touches, how a broken build says so, and the port runbook |
| [bytecode-fingerprint.md](bytecode-fingerprint.md) | How the mod tells that a game function it depends on changed its logic: the canonical text of Blueprint bytecode and its fingerprints |
| [votv-ui-style.md](votv-ui-style.md) | The game's own widget style, measured; binding for anything drawn inside the game's UI |

Before writing any entity-sync, hook or spawn-catch code, read these three:

| | |
|---|---|
| [coop-sync-doctrine.md](coop-sync-doctrine.md) | How a system gets synced here: foundation first, the authority table, the dispatch-seam ladder, brain parking, identity, the mandatory late-join answer, and the forbidden-crutch list |
| [coop-dispatch-visibility.md](coop-dispatch-visibility.md) | Will my hook even fire? Visible versus invisible Blueprint dispatch, and the trap that `init()` is Blueprint-internal |
| [coop-entity-expression-map.md](coop-entity-expression-map.md) | How each entity gets identity, expression and destruction, plus the duplication matrix |

## I maintain this

One page per subsystem, all on the same skeleton: purpose, how it works, who owns what, the wire
messages, the late-join answer, the known limits with their evidence, and the code map.

| | |
|---|---|
| [join.md](join.md) | Joining a game: admission, the save transfer, the connect replay, the join window, and the late-join rule every lane answers |
| [players.md](players.md) | The remote player: the puppet, the pose stream, names, skins, damage, death, sleep, inventory |
| [names.md](names.md) | A player's name, its colour and the plate over the head: who decides a name, and how a change reaches everyone |
| [seats.md](seats.md) | A player on a chair or a sofa: who sits where, one player to a seat, and how the others see it |
| [motion.md](motion.md) | Smooth motion: the three clocks, the window and the delayed ring, what a jump or a silence shows, what still moves 60 times a second |
| [moderation.md](moderation.md) | The roster, kick and ban, the host's commands, the rights a friend is given, the cheats |
| [props.md](props.md) | Props: identity, the birth and death seams, holding and throwing, containers, the props that change on their own |
| [props-switches.md](props-switches.md) | A light's, the hot plate's or the smoke alarm's switch, the butter churn and a custom picture: the host's state, a client's press asked and judged, the plate's heat level, the joiner's snapshot |
| [props-buckets.md](props-buckets.md) | Buckets and cement bags: the host's water and concrete, the rows, a client's verbs as asked families, a tipped bucket's pour, a carried one's fill, a dropped item's record gate |
| [radio-and-tv.md](radio-and-tv.md) | Radios and TVs: the placed radio, the TV and the ATV's radio keep the host's track, time and picture on every peer |
| [props-printer.md](props-printer.md) | The 3D printer: the host's print, the job a client's copy follows, the printed object and its stand-in, a client's ask and the host's node |
| [props-verbs.md](props-verbs.md) | Prop verbs, family by family (the treasure chest, the bee box): a client's verb asked and judged, a two-phase verb's grant, the host's state on every copy |
| [prop-coasting.md](prop-coasting.md) | Props in motion with no hand on them: the host's drive set, its feeders (a hook, a broom, a birth, a let-go, a body's push), the cap and the rest rule |
| [shots-rpg.md](shots-rpg.md) | The FunGun RPG: the firing peer's rocket and aim point, a watcher's copy, a joiner's replay and the host's bounds |
| [deployables.md](deployables.md) | The tools that leave an actor behind: the grappling hook and rope, the owner's stream, the anchor handoff, the tie that lives on the host |
| [piles.md](piles.md) | Trash piles: the host's id across pile and clump, the client's grab as an intent, the dispenser piles |
| [npcs-and-kerfur.md](npcs-and-kerfur.md) | Host-owned characters, the creatures each peer owns, the killer wisp, the roaches, and the kerfur robot across its two forms |
| [furfur.md](furfur.md) | The Furfur: the one player it haunts, its copy on every screen, the nightmare after it and the toilet at 03:33 |
| [events-and-weather.md](events-and-weather.md) | The clock, the weather, who rolls, the story events and how a client sees one fire, the event actors, the pyramid, the alarm, emails and the task |
| [story-scenes.md](story-scenes.md) | The fridge that knocks, the skeleton in the chair, the skull ritual, the blood skeleton, the steppers and the Rozital ship |
| [world-sounds.md](world-sounds.md) | The sounds one player's game plays and the others hear: what a player's acts and the host's world play, the table they cross by, what the host judges |
| [signals.md](signals.md) | The signal workstation: occupancy, the desk, the download simulation, the catch and the dishes, the deck, drives and racks, the laptop, the database, and the upgrades |
| [devices.md](devices.md) | Doors, keypads, lights, the power panel, the turbine, windows and grime, the drone, the signal servers |
| [fuel-machines.md](fuel-machines.md) | The woodchipper and the portable generator: fuel, on/off, a client's pour and press |
| [base-computer.md](base-computer.md) | The base laptop and the economy: the balance, upgrades, the laptop's tab and inbox, shop orders, the coin gun, the floppy slot |
| [laptop-cameras.md](laptop-cameras.md) | The security cameras the base's laptop lists: which one is lit for everybody, where each looks and what it is called, and who decides |
| [photos.md](photos.md) | The laptop's photo album: one album for every player, its numbers, prints and deletions, what the host takes from a guest, and the joiner |
| [vehicles.md](vehicles.md) | The ATV: a mirror that runs the vehicle's physics natively and is steered, the two authority predicates, the condition that travels |
| [ui.md](ui.md) | The native screens, the Tools window, the HUD, and the game's notifications |
| [send-path.md](send-path.md) | How fast each connection is paced, measured rather than configured; who may fill a send buffer, and where a held-back send waits |
| [master-server.md](master-server.md) | The lobby list, the join brokering, the signaling relay and TURN, self-hosting |
| [voice-and-chat.md](voice-and-chat.md) | Host-authored chat and its history, pings, proximity voice over the same connection |

And the two maps:

| | |
|---|---|
| [code-map.md](code-map.md) | Where every concept lives: one folder each, and the files in it |
| [status.md](status.md) | What is synced, system by system, who owns it, and how far each one is |

## How to read a claim in these docs

Status and evidence are tagged, and the tags are load-bearing:

| Tag | Means |
|---|---|
| `[V]` | measured, with a citation: a log line, a disassembly, a file and line |
| `[RD]` | derived from reverse engineering, not directly observed running |
| `[?]` | unverified: a hypothesis wearing a claim's clothes |
| DESIGN vs AS-BUILT | what was planned vs what shipped. These drift, and the docs say when they did |

A doc that says something works without naming its evidence is a bug in the doc.
