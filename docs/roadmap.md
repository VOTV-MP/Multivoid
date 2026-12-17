# Roadmap

Multivoid is a drop-in co-op mod, and the work ahead is one thing done to the end: every system of
the game played together. The host stays the authority for its world; there is no plan to move
authority out of the host's game into a separate process. The same four items are on the
[README](../README.md).

| # | Item | Status |
|--|--|--|
| 1 | **Co-op for every system** of the game | **current**: building by clients and the remaining world events are being worked on now |
| 2 | **Voices of the Void 0.10** | 0.10 is out as an alpha preview; Multivoid stays on 0.9.0n, the stable version, and moves once a stable 0.10 build ships |
| 3 | **Russian interface**, and the mod following the language chosen in the game | planned |
| 4 | **Demo Tools**: record your play and replay it as ghost players, with camera paths, for videos and trailers | planned |

## Co-op for every system (current)

**Built.** The multiplayer foundation: the transport (GameNetworkingSockets, LAN and Internet with
NAT traversal), sessions of up to sixteen peers (the host's limit, two by default) with a mutual key-based admission and an optional
password, the master server and the server browser, the join pipeline (the host's world streamed
to the joiner, then a connect snapshot), remote players with skins, ragdolls, nameplates, chat and
voice, and the synced world listed on the front page: props, piles, NPCs and the kerfur cycle,
events, weather, the keyed devices, the signal-processing pipeline, the ATV, sleep, damage and
death.

**Remaining.** Play-testing breadth (much of the synced world has been exercised by scripted
runs and not yet by people playing), the tail of game systems still unsynced
([scope.md](scope.md) says which), and the subsystems shipped in a shape the project
does not accept as final: the ATV mirror still neutralises the engine's own actor instead of
driving it, and is queued for a proper rebuild. The trash piles have had theirs: both forms are
now the game's own actor with the verbs that would author a transition refused, and at a join the
client binds the piles it loaded itself rather than standing copies beside them
([piles.md](piles.md)). The per-system status is [status.md](status.md).

**Right now.** The repository itself: the public tree is being rewritten for people, one document
per subsystem, with the rules in [../CONTRIBUTING.md](../CONTRIBUTING.md) enforced by a commit hook
and CI gates.

## Voices of the Void 0.10

0.10 is out as an alpha preview and is not supported. The mod targets one game version at a time
(the game target in the version pair, see [release.md](release.md)); it adapts to 0.10 when a stable
0.10 build ships, not before.

## Russian interface

The interface is translated through the locale packs
([../src/votv-coop/locale/README.md](../src/votv-coop/locale/README.md)). Next: a Russian pack, and
the mod picking its language from the one chosen in the game rather than a separate setting.

## Demo Tools

Recording a play session and replaying it as ghost players, with camera paths, so that videos and
trailers can be made from a real run. Part of Multivoid, not a separate tool.
