# Joining a game

## Purpose

What happens between pressing Join and standing in the host's world, and what a peer who joins
in the middle of anything receives. This page covers admission, the save transfer, the client's
world load, the connect replay, the races inside the join window, a world change mid-session,
and leaving and rejoining. The per-system late-join answers are the "Late join" column of
[status.md](status.md); the rule behind them is here.

## How it works

A joiner never generates its own world. Two copies of the game started from the same save
diverge at once: random litter, first-run spawns and per-process keys differ, and nothing
reconciles them afterwards. So the joiner boots from the host's live world, and only what changed
since that capture is replayed on top. History is never replayed; current state is.

### 1. Connect and admission

The server list is asked only with Master server and relay on (Settings > Multiplayer: Connection, on by default): with
it off the Public tab says so, offers a Turn on button (so does the Join by code window) and asks nothing, a join that needs our relay is refused (`MV-J34`), and
Join by IP still dials the address typed, and a host with Port forwarding (UDP) still starts with Show in the server browser
unticked (`coop/net/online_services`, `coop/session/host_start`). Join by code also uses the server list, so it needs Master
server and relay. The Skins screen's tab "Model catalog" is not governed by that switch: opening it asks
GitHub for the list, and the tab says who sees your address `[?]`.

The browser or a typed address produces a session config (`coop/session/session_manager`) and the
transport connects. Before a seat is spent, the two ends run the admission exchange: the client
sends a nonce, the host answers with its own nonce and a signature over both, the client signs
back, and the password proof rides inside that reply (`coop/net/peer_admission`,
`coop/net/lobby_password`). The host then assigns a slot, and that assignment is the client's
signal to begin: there is no fourth "I am done" message. Each peer's Join carries its element id,
nickname, skin, preferences, game target, build claim and game build (`coop/session/player_handshake`); the host asserts
who occupies each slot with roster rows, re-sent as state rather than announced as events, and a
row whose player number is zero means the slot is empty. That is how a departure reaches a
client: it conforms to the current row, it never observes an absence.

The version gate runs twice here. The build number is part of every packet header, so a peer on
another build never parses a message at all. The game target rides the Join payload and is
compared byte for byte; on a mismatch the host kicks with a reason and the client shows why. The
game build each side runs (`coop/game_build`: the executable's link stamp and the pak's index
hash) follows it and is compared the same way, so one Multivoid on two different games is refused.
The build's own hash rides the same payload, and a signed build sends its release signature just
ahead of it, in a message of its own. The host checks that signature itself: a host on a release
build refuses another build (MV-H30), and a host on an unsigned build refuses a release one
(MV-H31), unless the host allows other builds ([versioning.md](versioning.md)).

Before any of that, at the accept edge, the host applies two policies that cost no handshake and
no seat. First, an address the host ended for sending more than a player can is refused for ten minutes (`MV-H32`; the
identity it proved is refused the same way at its proof). Then a per-address connection cap in the shape of MTA's join-flood
protection, sixteen connections per thirty seconds by default (a full lobby behind one address) and then thirty seconds of refusal
(`MV-H29`; the numbers are the `net.connect_cap` and `net.connect_window_s` settings, and 0
turns the cap off). On the internet lane no address is known when a connection arrives, because
no route exists yet, so such an arrival is counted at its identity proof instead: by the address
its route reports, or by the identity it proves when the route is relayed. A second instance of
the same per-source history bounds password guesses at the proof, ten failures in ten minutes
(`coop/net/connect_history`).

The host may change the password while the game runs, with **Change** on the pause menu's Players page, and each join is judged by
the password of that moment (`coop/net/lobby_access`). A join caught between the host's challenge and its own proof is refused as
one that needs a password (`MV-H02`), not as a wrong guess, and the failures counted against the earlier password are forgotten.
Nobody already in the game is asked again; a player who leaves and comes back needs the password that stands then. The server
list hears of the change with the next beat, which the change asks for at once (`coop/session/host_access`).

The ban list is checked right after the identity proof, before a seat is given, as MTA checks a
serial and an IP at join: the id the proof established, and the connection's own address when the
path is not relayed. So a ban holds on every transport, and the refusal carries the stored
reason (`MV-H18`).

Until a client's world is up, the host sends it only a short list of engine-free kinds: the
roster family (slot, roster rows, skin, nameplate and colour preferences), the save transfer,
the per-player inventory, story-event fires (queued on the receiver until its world exists), and
the ready announce itself. Everything else waits behind the world-ready gate. A queue would
duplicate the connect replay, so lines broadcast to a not-yet-ready slot are dropped on purpose
and the lanes that care carry a seed instead (step 5).

### 2. Save transfer

The client asks for the host's world. The host captures its live world into a scratch slot
through the game's own save path (`ue_wrap/engine/save_capture`). The game's gather of the world
into its save object (`mainGamemode::saveObjects`) returns without gathering while the game
counts an event as running, and so do the two gathers it calls, of the doors, lights and keypads
(`saveTriggers`) and of the primitives. For the game that means "no saving during an event"; for a
capture it would mean a world from the last gather handed over as the live one: props the host
destroyed since standing again in the joiner's world. So for the span of the capture's own call
the wrapper refuses the event test those three functions make, at the script loop
(`ue_wrap/core/script_gate`), and refuses the capture when it cannot show that the world gather
ran, so that the stale fallback below is taken knowingly. What a forced gather lets through: the
gather writes the host's live save object in the middle of an event, which the game itself never
does, and nothing puts it back, so a save the host makes later in the same event (it does not
gather either) writes that mid-event world to the host's own slot; and event actors that
implement the save interface are gathered like any other actor and ride the blob. Many do, by
inheritance: of the 87 classes that register an event, 21 implement it, eleven through
`actor_save_C`, seven through `prop_C`, and `ATV`, `kerfurOmega` and `firetank` directly. A mirror
lane that owns such a class already refuses its local spawn on a client; for the rest the joiner
runs the event's own actor from its saved state. Neither has been measured per class.
The host then sends the file as one bulk transfer of the Save type on the transfer lane, up to 128 MiB, paced by send-buffer backpressure (`coop/net/bulk`, `coop/save/save_transfer`); a world past the bound ends that join with MV-H36 and tells the host's player why, and a host whose own sender refuses the stream ends it at once with MV-H38. The game
writes a save in place, with no rename, so the file is trusted only when its size and timestamp
hold across two polls and two full reads agree. A joiner that asks while the host is still loading its
world -- a quick rejoin after a rehost lands seconds after the host is up -- waits for that world, the
host saying it is capturing, and then gets the live capture, with the join snapshots the seeds diff
against; a host world that never comes in ends that join as the host never preparing it. If the live
capture cannot run otherwise, at the menu or with the world identity unreadable, the host streams its
slot file as it is on disk (the stale fallback; the reconcile in step 6 owns the difference, and the
meadow, signal and email seeds are skipped).
If the host has no save at all, it sends an empty stream and the joiner boots a fresh world.

Prepended to the blob, under the same checksum, is the identity sidecar: the map from the save's
array index to the host's element id for the objects the save keeps without a key (chip piles and
powered-off kerfur bodies).

The client verifies the checksum, writes the blob as `zcoop_<pid>.sav`, a prefix the game's load
menu never lists and a name two peers on one machine cannot share, and loads it through the game's
own loader with the host's game mode. Every prop is placed by the engine, at rest, with the host's
keys. The slot lives for the session (the game re-reads it for sub-level saves), is deleted at
disconnect, and a boot sweep removes stale ones older than an hour. The global progression file
is never transferred.

The join's cover (`coop/session/join_progress`, `ui/join_cover`) names each step: connecting, waiting
for the host's save, downloading in bytes, loading the world, receiving the snapshot [?].

### 3. Pre-world state

The joiner's own profile (what they carry, wear and hold, their vitals, and where they stood) is
per player and never crosses the wire as gameplay: the host stores it per save under the peer's
identity and pushes it right after the Join, before the world exists, so it is substituted into
the save object in the one window before the game materialises the world from it
(`coop/items/player_inventory_sync`). The join boot arms that substitution for the load it is
about to make, and the placement of the first body uses the profile's position once, or
the start point on a first join: the KPP gate while the world is a fresh game (day 0 to 2, where a
new game's host starts), and from day 3 on the floor beside the base's bed (`coop/player/shelter_spot`,
the spot a revive wakes on too; the KPP gate when no bed is found). The day is read when the
start point is placed, so the rule follows the world the joiner stands in. The bed is one of the
save's props, so the start point is placed on the tick the client announces its world ready,
before its pose streams. The profile's position waits for
the same tick (`coop/session/join_placement`): until then the world is not ready to stand on, a
frozen lake's ice for one, which turns solid only when the game's season update has run. The save
object's `playerTransform`, which on a client still held the host's, gets the KPP for the load and
the profile's position at the placement: the game's own check for a player behind geometry sends
them there.

### 4. World load and quiescence

The game's loader destroys and respawns the world's props as it reads the save. Those destroys
are the client's own rebuild churn, and broadcasting them would destroy the host's copies by key
(a bare client join would strip the host of most of its keyed props), so the destroy seam runs
inside a world-load episode that suppresses the broadcast
(`coop/session/world_load_episode`). The loader's last step is the gamemode's `loadObjects`, the
world's save replay. It deletes the map's own grime decals and spawns the save's at the same places; those deletes are
no end, so the host retires every grime element without an end as the replay begins and mints the save's decals anew
(`coop/interactables/grime_decal_host`). A rehost
in one game process had read them as wipes to zero and lowered 889 of the save's decals with them
(Ghezra/Multivoid#36) `[V]` (the reload-churn autotest's host arm, `VOTVCOOP_RUN_RELOAD_CHURN=1 VOTVCOOP_RELOAD_HOST=1`,
build 4be79d00: a rehost whose replay ran with the session live lowered none, and with the lane's watch of the replay off
it lowered 935; a rehost through the menu replays with the session down, which the arm does not count). `coop/session/save_replay_watch` watches the replay by name on a client, and the quiescence probe opens
only once it has returned in the world the client stands in. From then on the probe runs: five times a
second it counts the load-tail population, and the load is settled when the count holds across
consecutive scans. The second probe, which the sweep waits on after the snapshot, leaves what the host streams
out of the count: a flesh rain's five births a second kept it moving, and the client's pose waits on it `[V]`
(`join_pose_drill`). A native its own late load bears, bound as a save-native mirror, still counts `[?]`.
One absolute deadline bounds a pathological load; past it the client announces
anyway, logged loudly as degraded. The wait for the replay itself has no deadline on a join beyond the
loading phase's budget, which names the gate ("the save has not finished loading"); a watch that
cannot see the replay (the script gate refused it, or the game build has no such function) ends the
join at once (`MV-J32`), and a world change's replay that does not return within 120 s ends the
session (`MV-J27`) `[?]`.

The client announces ready once per world, when a gameplay world is up, the prop registry is
seeded for that world, no purge is running, the world's save replay has returned, the probe has
settled, and the prop key index holds the world (`coop/session/net_pump`). This is the join barrier:
no authoritative state lands in a world that is still churning. The key index term has no deadline and no degraded announce: an index that
does not hold the world would duplicate it, so a build whose index cannot exist ends the join
(`MV-J32`) instead, and on any other build the term clears once the index has seeded and the
object index's last drain left no backlog, the session's first ticks. On
every appearance in a co-op world the client is placed by the mod, never left at the host's saved
position that the transferred save carries: at the last spot its profile says it was standing
on, once, for a returning player, and at the base gate otherwise.

### 5. Connect replay

On the ready announce the host runs the replay for that slot, in this order
(`coop/session/subsystems`):

1. **Explicit deletes.** One destroy per keyed prop the joiner's blob had and the host's live
   world lacks (grabbed, eaten, converted during the download). The joiner drops exactly
   those instead of inferring them. A wall, nail or poster is deleted the same way, by its
   own `BuildingSnapshot` op: the host keeps the keys and places of the pieces its world holds
   when the joiner's save is cut and names each one no live piece holds at the replay, both
   sets read from walks of the world and never from element rows, so a piece the host never
   made a row for cannot read as gone (`coop/building/building_join`). Two copies can share a
   baked key, so of the pieces that share one the held ones are paired with the cut's nearest
   first, and the one left over is named by its key and place. The joiner destroys its copy
   with the nail's drop suppressed. The host's pieces themselves follow in the replay's
   state step: one `piece` op each, the joiner binds its own copy by key (the one nearest the
   host's place when copies share the key, each copy at most once) and the op `end`
   closes the list `[?]`. For a wall, poster, rug or nail each `piece` is followed by its `BuildingState` state op (the record, whether the wall was damaged since it loaded, and a nail's suffix: the host ids of its ends and attachment); a nail copy links when both its ends are bound here, before the `end`; a copy the joiner has no match for is built from it once the replay has settled and the join's load tail has quiesced `[?]`.
2. **The snapshot bracket.** A begin marker, one spawn per live keyed prop, an end marker. On the
   client an existing actor is adopted by key, a missing one is created, and a transform that
   differs converges to the host's. A prop whose class keeps save state of its own has its record
   sent behind its own spawn, in the same drain, so the joiner takes the host's copy of state its
   transferred save may predate; the drain's own pacing is what keeps that off the wire in a burst.
3. **Position corrections** for the save-authoritative objects the host moved during the window.
   Each carries the host's drive context for the prop (claim generation and open), and the client
   drops one older than a drive END still on its copy; a prop a hand held after its correction went
   out gets a follow-up after the release `[?]`.
4. **Every state lane's current state**, each in its own kind: held items, weather, doors, lights
   and containers, keypads, the sky, power, the ATV, the drone, the turbine, device
   occupancy, the console and desk, physical modules, drives and racks, the laptop and its
   buffer, the floppy box, container contents, the dish, sleep, the decode pane, voice states,
   windows, grime, trash piles, NPCs and world actors, the balance, hand items, in-flight events,
   the alarm, server boxes, roaches, the pyramid gather, event cues, and the chat record, which
   lands retained rather than replayed across the screen.
5. **Seeds** for the lanes whose lines were broadcast during the load window: a multiset of the
   lane's content is captured at the blob instant, and at the ready edge the delta against the
   live state is sent as appends and hash-keyed deletes, then the lines still waiting in the
   host's pen that other clients sent before the joiner was ready (`coop/session/join_seed`, for
   saved signals, emails and the meadow database; the meadow seed ends with the order). A list
   that cannot be read at the ready edge, the host being between two worlds, leaves the seed
   owed: it runs once the list is back `[?]`. Before the slot is marked ready, the saved-signal
   and email lanes run their poll once, so the peers ready then are told what the lists hold
   and the joiner gets it once, by its seed; a row whose send was refused is left out of the
   seed and reaches everyone by the next poll `[?]`.

Steps 3 to 5, and every other default-lane send to the slot while its snapshot runs, are held by the
slot's join gate and reach the wire after the spawns and before the end marker, so a seed never
precedes the prop it names `[?]`.

### 6. Reconcile and reveal

The begin marker arms a claim bracket on the client: every actor a spawn binds is claimed. The
end marker arms the divergence sweep, deferred to quiescence: the locals the host never claimed
are the client's save-loaded world minus the host's, and they go
(`coop/props/join_membership_sweep`). Two bounds keep a racing bracket from wiping a world: a
per-class completeness floor keeps a class when the host expressed fewer of it than the joiner's
census counted, and a valve aborts a sweep that would remove more than half of what it sees.

Visually the joiner never sees the reconcile. The join's cover stands from the press of Join and fades
out when the primary world is assembled, at the end marker plus the spawn drain, seconds before
quiescence (`ui/join_cover`, its request `coop/session/join_curtain_state`); a join that ends early
keeps it up until the main menu is on screen, or for a minute when the travel never arrives [?]. Every host mirror spawns hidden (`coop/element/mirror_defer`): an
NPC or a prop held for its local twin without collision, any other prop with only the physics
collision of each primitive it owns, so no trace reaches it yet it rests on the floor `[?]`; the confirmed ones are revealed as the cover lifts, the ones
still pending adjudication are revealed at quiescence, after the sweep has run.

### The join window

Between the blob capture and the client's quiescence the host keeps playing, and every change
it makes has an owner: deletes by the blob diff, adds and moves by the bracket and the
corrections, lines by the seeds, roster changes by the pre-world set. Identity across the two
channels is the hard part. A keyed prop is the same object on both sides by its key, because
both loaded the same bytes. An object the save keeps without a key (a chip pile, a kerfur body)
is tied to its host id by the exact position it had at the blob instant, carried on the spawn
that delivers it and matched at quiescence (`coop/props/pile_spawn_bind`,
`coop/element/quiescence_drain`, `coop/creatures/kerfur_reconcile`); a pile the host grabs
inside the window has its id minted at the grab edge so the identity survives the pile-to-clump
change of actor. That position is the capture's alone: the blob capture records it in the tick the
save is serialised and nothing writes it afterwards, so a pile that loops between pile and clump
while the joiner loads keeps the key its save holds. The spawn is the key's one carrier (a later
convert carries none), and the snapshot drain is keyed by id: each id is resolved to its element's
current actor at its turn, so an entity that changes form mid-drain still gets its row `[?]`. The
index-to-id sidecar of step 2 is the intended replacement for the position match; see the limits.

### A world change mid-session

A level travel replaces the engine world (a cave is not one: the caves are the gameplay map's own,
kept by its `caveMaster`). The client's registry re-seeds, and when the current world differs from
the one this connection settled on, the client re-announces after the new world's save replay has
returned and a fresh probe session settles its load tail; the host runs the connect replay again. The replay is idempotent, and the
join-once placement is not repeated. The lanes that refuse a client's own calls of a device's verbs
(doors, light groups, keypads) run a call natively while its object is in a world the client has
not announced ready: that world's load is the host's save (`coop::net_pump::IsInAnnouncedWorld`).

The element ids follow the world, not the session: at the change itself, on either role and with no
session, the local rows of the world that ended are retired (`coop/element/world_end` for props,
`coop/interactables/grime_decal_host` for grime decals), and the next session's tick frees their ids
before its first message, so a process that stops hosting can take another host's ids; mirrors stay
the session's `[RD]`.

### Leaving and rejoining

A slot teardown is a roster-row transition: the leaver's mirrors, proxies, seed brackets and
half-assembled transfers are dropped, its send gate closes, and the slot is recycled with no
observable absence. A rejoin runs the whole pipeline again; after death a client returns to the
menu and may rejoin. The host owns the save throughout. A client cannot write the world save: a
native detour at the engine's one write chokepoint cancels the world-save container on a client
(`coop/save/save_block`), the pause-menu Save button is greyed out to say so
(`coop/save/save_button_disable`), and the host's save directory is backed up before a session
because the game's in-place writes leave no other recovery (`coop/save/save_guard`). A backup holds the
game's saves and, in `multivoid-inventories`, the guests' inventories stored beside the save being
hosted and beside its main save, with the guests' ids and names; a restored save goes back together
with that folder. Kept are the newest three complete backups and the newest of each of the last seven
days that have one, the daily ones going while all of them exceed 2 GiB, and apart from them the newest
three named `_partial`, which lack a file that could not be copied or could not take their final name.
None is made when the newest complete one already holds every file as it is, only folders named as
these are counted or removed, and a backup never holds the player key `[?]`. Every player
still learns of a save (`coop/save/save_notice`): when the engine writes the hosted world's save
object under a slot of the game's own -- the player's save or the autosave, not a join's scratch
capture or the save-slot menu's own writes -- the host puts "<host> saved the game" in its chat feed
and sends `WorldSaved`, and each client shows the same line. The game's SAVED indicator stays the
host's: `mainGamemode.saveAnim` called on a client's gamemode showed nothing, while the line showed
`[V]` (a two-peer run, the host saving). While the game counts an event as running, `mainGamemode.save`
shows the host the game's error and returns without a write, and with `bypassEvent` it writes the slot
without gathering the world. The notice watches `save` for the first and hears the write for the second, and
both lines say the host tried to save but the game cannot save during an event. `[V]` A save that an earlier test of `save` refuses (a dream, the Custom mode, mid air), pressed or the game's own autosave, sends nothing `[?]`.
`harness/autotest/autotest_save_notice.cpp`: the game's own `save` on the host with no event, with one set by
`lib_C.setEvent`, with `bypassEvent` during it, and after it; each read on both peers. A write made while the event state cannot be read says the save may not have taken `[?]` (no drill makes the state unreadable).

On the P2P route a rejoin also depends on something the host does not think about: its own
registration with the signaling relay, which is one long-lived TCP connection that carries no
traffic between joins. A host that has seated its peers sends nothing there until the next joiner
dials, and an idle path can die without a FIN -- after which the host is unreachable while looking
perfectly healthy, because its listen socket is still open and its lobby is still listed by a
separate 30 s heartbeat. Joiners then burn a dial timeout against a server the browser offers them.
Both ends now keep that flow warm and observable with TCP keepalive, and the client gives up on a
connect that never completes (a non-blocking connect reports failure exactly as it reports progress,
so without a deadline one retry into a relay that was briefly away -- a restart, a deploy -- would
strand the peer for the life of the process).

Keepalive answers a narrower question than it looks, though: it proves the SOCKET, while what a
joiner needs is that the relay still routes the host's NAME to that socket. The two come apart
whenever something in between terminates TCP and answers the probes itself, and whenever the relay
is up but has stopped routing -- so a peer now asks the question it actually cares about, directly.
Every 20 seconds it sends the relay a line addressed to its own identity, which comes back only
while the registration is live; 45 seconds without one of those answers retires the registration and
rebuilds it on a fresh connection. It is the ANSWER that counts, not traffic: a player's own data on
that socket says nothing about whether the relay still knows the host's name. A host whose registration dies therefore repairs itself, with the world and the
session kept, and re-hosting is not the remedy.

### A phase that stops, rather than a join that runs long

Each phase of a join waits on a token that has to keep advancing, and fails naming that phase when
it stops: a byte of the download, a prop of the bracket, or the host's own once-a-second
`JoinPhaseNote` saying which phase it is working and how far in. The host beacons while it captures
its world, while it streams it, while it enqueues the bracket, while the link drains it (the
Draining phase, whose numerator is the KiB delivered), and -- the case nothing else covers --
while it is HOLDING the bracket because its own registry does not yet express its world. The
joiner's screen names the side that is working, and a failure names the phase, whether the host went
quiet or answered every second and got nowhere.

A beacon on its own is liveness, not progress. A host repeating one phase with the same numerator is
alive and stuck, and the wait ends on its budget all the same: measured, a host holding its bracket
kept a joiner waiting through 125 beacons and two minutes before this rule, and ends it at thirty
seconds after. Once the host has enqueued the whole bracket, nothing on its side can stall, so the
Draining beacon carries the delivered KiB and renews the joiner's wait only while that number rises:
a slow link joins slowly, and a link that stops delivering ends the wait at thirty seconds like any
other. The beacon stops when a link sample taken after the close finds at most one packet owed. The
engine's own world load is deliberately unwatched from here -- it is local and opaque, and the boot
loop owns its cap.

### When a join ends early

A join that cannot be established, and a session that ends after it, both close with a modal:
"Could not connect" or "Disconnected", one sentence, the site's own words, and a stable code to paste
into a report; a cancel is silent (`coop/net/end_reason`, `ui/end_reason_dialog`). The letter says
who decided: `J` the joiner; `H` the host, whose refusal travels as the transport's application
end reason, so both ends log one code; `T` the transport. `MV-J28` and `MV-J32` also refuse a host's own
start in the Host this game window, before its world loads: the sentence stands on the window's status
line, the code in the log.

A join that ends before it completed, whatever ended it (a cancel, a connection that could not be
made or was refused, the host closing the link before its world loads, a phase that timed out, a
world that would not load or arrived damaged), puts the player at the main menu with the server
browser, where a menu join starts (the one exception is a test scenario that joins from a world it
booted into, which keeps that world when the join is refused): one already standing in the host's
world, which the join loaded, is taken to the menu first by the travel the game's own quit runs
(`harness/join_leave`, `harness/session_runtime`). MTA likewise forces its main menu back after
every disconnect; the browser is this mod's. A session that ends another way (a death the revive
gives up on, a quit, or the host closing the link once its world has started to load) travels to the
menu from the session itself, without the browser (`coop/session/net_pump`). When the game will not
travel, the player is told so (`MV-J31`), unless the reason the session ended is already on screen.

| Code | Meaning |
|---|---|
| `MV-J01` | Could not reach the server list |
| `MV-J02` | The server list gave a bad address for this host |
| `MV-J03` | The join failed before it started; the log has the error |
| `MV-J04` | Could not start the connection |
| `MV-J05` | RETIRED. It was the whole-join failsafe, deleted in WP-B2; the code is never reissued, because a code in a field report has to keep meaning what it meant |
| `MV-J06` | The game is shutting down (never shown) |
| `MV-J07` | The host plays a different version of the game |
| `MV-J08` | The host runs a newer build of the mod; update to join |
| `MV-J09` | The host runs an older build of the mod; they need to update |
| `MV-J10` | Could not start the identity exchange with this host |
| `MV-J11` | The host sent an identity challenge this build cannot read |
| `MV-J12` | The host could not prove its identity, or tried to seat the joiner unproved |
| `MV-J13` | A password is wanted and nothing told this machine which host it was dialling |
| `MV-J14` | A password is wanted and none was given |
| `MV-J15` | The password proof could not be computed on this machine |
| `MV-J16` | The identity proof could not be sent |
| `MV-J17` | The joiner's own send backlog fell too far behind |
| `MV-J18` | This peer stopped its own session; the host logs it, the leaver never sees it |
| `MV-J19` | This machine was never registered with the relay at any point of the dial; it names no fault of the host's |
| `MV-J20` | The relay answered this machine's own name within one probe interval, and the host never answered at all |
| `MV-J21` | The host never finished preparing its world; it went quiet, or kept saying it was capturing and got nowhere |
| `MV-J22` | No byte of the world blob arrived for twenty seconds |
| `MV-J23` | The world bracket stopped coming: the host held it or stopped sending it, or the connection stopped delivering it |
| `MV-J24` | The engine never reached gameplay with the world the host sent |
| `MV-J25` | The world arrived damaged: its CRC failed, or the slot could not be written |
| `MV-J26` | The host never sent this player's inventory |
| `MV-J27` | The world loaded and this machine never got ready to announce it (the gate is named in the detail) |
| `MV-J28` | The player's `net.ice` is neither `all` nor `relay`, or `multivoid.ini` could not be read whole: locked or failing, or holding a zero byte or a UTF-16 mark (a file saved as UTF-16), the detail saying which of the two; nothing the policy governs starts until it is fixed |
| `MV-J29` | `net.ice=relay`, and the session has no TURN server to relay through |
| `MV-J30` | `net.ice=relay`, and the join is a direct one, which would show the host the player's address |
| `MV-J31` | The game would not travel to the main menu: from a world a join starts in, or after a session ended (its game mode refused the travel, or it never dispatched or arrived); the player is still in that world |
| `MV-J32` | The game's script loop or its save function could not be hooked at boot, or the prop key watches or the save-replay watch were refused: a prop's key is never seen written or the world's save replay cannot be seen to return, so props cannot be matched between players by key, or a world save goes unseen, so a client could save the host's world over its own and the guests' inventories would not be stored; no session starts, a join or a host's own, the host's before its world loads, and a join from a world before the world is left |
| `MV-J33` | The host's Join could not be read by this build: a field of its chain is missing, or a player choice in it has a value this build does not know; the detail says which |
| `MV-J34` | A session whose config came from our master's answer is started while the Master server and relay switch (`net.online_services`) is off, so the relay it names is not used; checked in `Session::Start` beside the ICE policy `[?]`; also a join by game code with the Public list selected, refused before any request (`session_manager::JoinByCode`) |
| `MV-J35` | A join by game code: no game on the selected server list holds this code (the list answered 404 `no such code`, or called its shape `bad code`) |
| `MV-J36` | A join by game code: the list's budget for codes that match nothing is spent (429 `busy`), for every player for a while |
| `MV-J37` | A join by game code: this address asked more often than the list allows (429 `rate`); wait a minute |
| `MV-J38` | A join by game code reached a server list that predates codes (400 `lobbyId required`) |
| `MV-J39` | A port forwarding host's own start: another process holds the UDP port, so nothing starts (`coop/net/udp_port_holder`) `[?]` |
| `MV-H01` | Wrong password |
| `MV-H02` | This server needs a password |
| `MV-H03` | Too many password attempts; try again in ten minutes |
| `MV-H04` | The host could not check the password |
| `MV-H05` | The identity proof did not verify |
| `MV-H06` | The connection presented no key identity |
| `MV-H07` | The identity changed during the exchange |
| `MV-H08` | The host could not read the hello |
| `MV-H09` | A second hello arrived on one connection |
| `MV-H10` | A proof arrived before a hello |
| `MV-H11` | The host could not read the proof |
| `MV-H12` | Something was sent before the identity was proved |
| `MV-H13` | The host received a malformed packet |
| `MV-H14` | The host has no randomness to challenge with |
| `MV-H15` | The host could not send its challenge |
| `MV-H16` | The identity proof did not arrive in time |
| `MV-H17` | The host was busy, and this connection was the slowest to prove itself |
| `MV-H18` | Banned from this server (by id or address, at the identity proof) |
| `MV-H19` | Banned by the host, or by a friend given the right, whom the text then names |
| `MV-H20` | Kicked by the host, or by a friend given the right, whom the text then names |
| `MV-H21` | The server is full |
| `MV-H22` | The host plays a different version of the game (the Join gate) |
| `MV-H23` | The mod build differs from the host's (the packet header gate) |
| `MV-H24` | A newer connection with the same identity replaced this one |
| `MV-H25` | The host ended the session |
| `MV-H26` | The host closed the connection: its send backlog fell too far behind |
| `MV-H27` | The host could not accept the connection |
| `MV-H28` | The host closed the connection with no code of its own; its words are shown |
| `MV-H29` | Too many connections in a short time from one address, or from one proved identity over a relayed internet route; the cap is a host setting |
| `MV-H30` | The host runs a release build and this client another one (its build hash differs); the popup says to install the release build |
| `MV-H31` | The host runs an unsigned build and this client a release one |
| `MV-H32` | This client sent more messages than the host's bound allows (a host setting), or was refused for ten minutes after such a close |
| `MV-H33` | This client asked the host for its world a second time in one visit, which the game never does |
| `MV-H34` | This client announced its world ready far more often than a join does (a flood past the host's replay burst) |
| `MV-H35` | The host's `/cremate` sent this player to the crematorium and the burn killed it |
| `MV-H36` | The host's world is past the bulk transfer's bound for a save (128 MiB), so it was never sent; the joiner ends with this code |
| `MV-H37` | This client sent the host a bulk transfer an honest sender never makes (a wrong stream id, length or field) |
| `MV-H38` | The host's own transfer refused to send the world (its worker did not start, the Save type was not registered, or its wire form passed the bound), so the joiner ends at once instead of waiting out the phase watchdog |
| `MV-H39` | This client sent the host three pictures an honest sender never makes (a structure the game's encoder never writes, a size that is not the object's, a meta that is not canonical, or pictures the decoder keeps rejecting) |
| `MV-H40` | This client sent the host a Join the host's build cannot read: a field of its chain is missing, or a player choice in it (the prefs byte, the colour flag) has a value the build does not know; the detail says which |
| `MV-H41` | This client proved the key the host itself runs on: two games that use one mod folder are one player; a mod folder of its own (in a mod manager, another profile) makes the second game a second player ([install.md](install.md#your-player-key)). A joiner from the server list ends with it before it dials, a direct one at the host |
| `MV-H42` | A white or black wisp had this player: the game left for the menu where the single-player game would have quit; joining again is possible |
| `MV-H43` | A white or black wisp ended the host's game |
| `MV-H44` | This game's own Multivoid files are not there this start: the folder the player chose is away, was moved, or cannot be read ([install.md](install.md#choosing-the-folder)). Said on this machine and never sent; it refuses a join as well as hosting. Single player is unaffected |
| `MV-T01` | No answer from the host, at the dial or later |
| `MV-T02` | No route to the host through its firewall or router |
| `MV-T03` | The signaling server could not reach the host |
| `MV-T04` | The transport's own handshake with the host failed |
| `MV-T05` | The connection was lost |

#### A dial that finds nothing says which half went quiet

The transport calls every dial that found nobody a timeout (`MV-T01`), which is true of a relay
this machine never reached, of a host whose registration died of idleness, and of a host that is
simply switched off -- and a player can act on none of it. The relay could answer `unroutable` and
settle it in one line, and it will not: that hands every token holder a presence oracle for any
identity it knows, the same reason a rejected inbound signal is answered with silence.

So the joiner builds the verdict from what it already owns, and names one only on evidence
(`coop/net/signaling_client.h`, `DialReport`; the judgement is `JudgeDial` in
`coop/net/session_status.cpp`). Two facts: whether the relay is still routing OUR own name to this
connection -- the registration echo above, which is the question a joiner's host failed -- and
whether any line came back from the identity we dialled. ANY line from that identity rules both
codes out -- a host that refuses at its own accept edge never reaches ICE either, but its refusal
still travels this channel and is counted before the transport ever sees it, so a host's own reason
and a link lost after a session ran are never relabelled.

The two verdicts answer in different tenses, because their sentences do. `MV-J20` needs the routing
to be working NOW: an echo answered within one probe interval, not merely inside the much longer
budget before a registration is given up on -- a relay that stopped routing a second after an echo
would otherwise still read as live for the next 44 s, and blame the host for our own silence.
`MV-J19` needs the opposite tense: no registration at any point of the whole dial, so a dial that
began on a live one and ended after the relay went away claims neither and leaves `MV-T01`
standing, and so does a socket whose first echo has not landed yet.

`MV-J20` deliberately does not claim the host is unregistered: from here a wedged host process, a
relay queue that dropped the line, a missing map entry, and a host still registered but with its
session stopped -- which answers nothing, because a refusal at that level is deliberately mute --
are one silence, and the sentence states the observation. The advice it gives -- try again in a
minute -- is rounded up from the registration echo's own measured repair window, which is
25-45 s plus a reconnect by design and has been measured at both ends of that range.

One honest limit on the separation itself: knowing a host's 64-hex identity, a dial now tells
"not reachable" from "answered" in one word rather than by reading a log. That is a smaller
leak than the relay answering would be -- it costs a full 10 s dial and a running game per
identity, where a relay answer would cost one connection and scale -- but it is not nothing,
and it is the reason the relay's own silence stays.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| the world at join | the host | its live world, captured and streamed whole |
| what changed since the capture | the host | explicit deletes, the snapshot bracket, position corrections, per-lane seeds |
| the ready signal | the client | announced after the world's save replay, at quiescence; the host never guesses when a world is loaded |
| the joiner's placement | the client | the profile's standing spot once, for a returning player; else the base gate |
| the joiner's profile (items, vitals, position) | the joiner; the host stores it | pushed before the world exists |
| the world save | the host only | clients are blocked at the write chokepoint |
| the reconcile verdict | the client, bounded | the membership sweep with a floor and a valve |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `AuthHello`, `AuthChallenge`, `AuthProof` | both | the admission exchange, before any slot exists |
| `AssignPeerSlot` | host to client | the slot and the host's element id; means admitted |
| `Join` | each peer | element id, nickname, skin, preferences, game target, build claim, game build |
| `RosterRow` | host to all | who occupies a slot, zero meaning empty, and the host's number for that occupancy; re-sent as state |
| `SaveTransferRequest`, `BulkBegin`, `BulkChunk`, `BulkEnd` | client, then host | the request; then the world as one bulk stream of the Save type (its Begin names the stream, its meta the game mode and the sidecar bytes; the receiver answers with one End) |
| `BulkBegin`, `BulkChunk`, `BulkEnd` (the Profile type) | both | the per-player profile, one bulk stream, pre-world |
| `ClientWorldReady` | client to host | once per world, after its save replay, at quiescence |
| `JoinPhaseNote` | host to one client | once a second while the host is working a phase of this join, or its link is delivering the bracket (`Draining`, `done` = KiB delivered): which phase, and how far in |
| `SnapshotBegin`, `PropSpawn`, `PropSnapPos`, `PropDestroy`, `SnapshotComplete` | host to one client | the bracket; a `PropSnapPos` carries the host's drive context for its prop, and the client drops one older than a drive END still on its copy `[?]` |
| `EventSnapshot` | host to one client | one per in-flight event |
| `BuildingSnapshot` | host to one client | the host's walls, nails, posters and rugs: one `piece` op each (element id, key, found-with key, class, where it stands), a `gone` op (key, where the copy stood) for a piece the joiner's save held that the host lost, and an `end` op last |
| `BuildingState` | host to every ready client | one chunked blob per op: a wall, poster, rug or nail born (id, key, class, record, and a nail's suffix), its record changed (the record, whether the wall took damage since it loaded, and a nail's suffix), destroyed (id); the join sends the changed-record op after each `BuildingSnapshot` piece |
| `ChatLine` | host to one client | the retained chat record, one line each |
| `WorldSaved` | host to all | the host saved its world or tried to: saved, an event was running, or written with the event state unreadable ("may not have taken"); the host's count of its attempts this session |

Every state lane adds its own kind for step 5.4; the family routers in `coop/dispatch/` own them.

## Late join

A peer joining mid-event, mid-download, mid-drive or mid-anything converges to the host's current
state, and a lane is not done until its answer is written and built. The answers take five
shapes: a **snapshot** re-sends the current state; a **seed** sends the delta since the blob
instant; a **park** disables the joiner's own copy until authority arrives; a **replay** re-runs
an in-flight event on the joiner from the start, with an override that bypasses the "already
happened" record the transferred save carries; an **unlatch** releases a hold the joiner arrived
under. "Don't join during X" is not an answer.

The rule the answers stand on: the host's tracking seams gate on hosting, never on "a peer is
connected". An event actor spawned while the host is alone must still be tracked, or the snapshot
has nothing to send when someone joins. Two residuals are accepted by design: one-shot effects
(a click, a running ping's stage visuals) are missed, and a lane-owned event on the joiner does
not raise the game's own active-event counter, whose save and pause blocks the mod holds anyway.

The fallen leaves of an autumn are a **replay**: the host keeps them in a record of their own, apart from the spills, and
sends it again with the spills to a joiner, who makes each at the host's place; a leaf's end reaches a joiner that holds
its bind as the host's `kEnd` of the leaf's grime element, and no other message. The `leaves_join` arm of the clean drill proves it (a client rejoins
after the leaves fell and must hold the host's at the host's places) `[?]`: built, not yet run.

## Known limits

| Limit | Evidence |
|---|---|
| A save the game refuses for another reason (a dream, the Custom mode, mid air) reaches no player as a line: those tests run before the event test in `save`, the notice reads them in the game's order (and logs which one refused), and the event is blamed only when it is the test that refuses | `[RD]` the script of `mainGamemode_C.save`, the gate order; the live firing `[?]` |
| The transfer runs at a rate the mod measures per connection, climbing from about 145 KB/s to whatever the link acknowledges carrying; the transport itself contributes no bandwidth estimation, so a link that genuinely is slow is still a long download | `[V]` `coop/net/send_rate_control`, `coop/net/connection_tuning` |
| The world load is capped by one absolute deadline on the probe; a load past it announces into a world that may still be churning, logged as degraded. The wait for the world's save replay has the loading phase's budget on a join, and 120 s on a world change | `[V]` `coop/session/world_load_episode` |
| Keyless save-loaded objects are matched by position; the index-to-id sidecar is built and transferred, and its bind is off by default, behind the `save_identity_bind` developer flag | `[V]` `coop/config/config_registry_rows.inc`, `coop/props/save_identity_bind` |
| A host change inside the window that post-dates the snapshot (a kerfur turned off) materialises at quiescence, after the cover has lifted, as a visible pop-in | `[V]` `coop/element/mirror_defer` holds it until quiescence |
| A local save-loaded actor repositioned after the cover lifts is visible: the cover lifts at the end marker, before quiescence, a short cover being chosen over a long blank screen | `[V]` `coop/session/join_progress` |
| The stale fallback streams the on-disk slot, which may be older than the live world, and the meadow, signal and email seeds are skipped for that join; it is not taken while the host is loading its world, which the joiner waits for instead | `[V]` `coop/save/save_transfer` logs it |
| NOTHING stands behind the phase tokens. The whole-join failsafe is deleted (WP-B2): a join ends when a phase's token stops or the transport dies, never because a sum of independent durations crossed a number | `[V]` `coop/session/join_progress` |
| The tokens are driven from `harness::pump::TickWatchdogs`, on the thread that drives the join, NOT from the present: a player's game has no present hook, so a budget reachable only through it would be dead | `[?]` `harness/pump.cpp`, `harness/session_runtime.cpp` |
| The divergence sweep aborts at its half-of-the-world valve and leaves the joiner's excess keyed props in place, unbound | `[V]` `coop/props/join_membership_sweep` |
| A wall, nail or poster with no usable key (empty, `None`, or over 31 characters) is given no row by the host and named by no op: the host counts it, and both peers keep their own copy from the save, a copy the host destroys in the join window included | `[V]` `coop/building/building_enrol` counts it, `coop/building/building_join` leaves it out |
| A join on the stale fallback keeps no capture of the host's pieces, so it is told no `gone`: a piece the host lost since its last save stands on that joiner, whose `piece` ops still bind the copies the host holds | `[V]` `coop/building/building_join`, `coop/save/save_transfer` take the capture on the live path only |
| A nail named gone is destroyed on the joiner only while the watch on `nail_C`'s destroy is live: while it has not settled the `gone` waits, and when the load tail ends first or the watch is dead the copy stands, logged | `[?]` until the building join drill's j2b runs; `coop/building/building_join`, `coop/building/building_adopt` |

## Code map

| Concept | Files |
|---|---|
| the browser to a session config | `coop/session/session_manager`, `coop/session/host_start` |
| admission and identity | `coop/net/peer_identity`, `coop/net/peer_admission`, `coop/net/lobby_password`, `coop/net/lobby_access` (the running game's password) |
| the handshake | `coop/session/player_handshake` with its version, nickname, preferences and roster halves |
| the client join state machine and its screen | `coop/session/join_progress`, `coop/session/join_curtain_state`, `ui/join_cover`, `ui/end_reason_dialog` |
| why a join or a session ended, as a code | `coop/net/end_reason` |
| the save transfer | `coop/save/save_transfer`, `ue_wrap/engine/save_capture`, `coop/props/save_identity_map`, `coop/props/save_identity_bind` |
| the host owns the save | `coop/save/save_guard`, `coop/save/save_block`, `coop/save/save_button_disable`, `coop/save/save_notice`, `coop/save/save_indicator_suppress` |
| the world-load episode and the probe | `coop/session/world_load_episode`, `coop/session/save_replay_watch` |
| the announce, the placement, the edges | `coop/session/net_pump`, `coop/session/join_placement`, `coop/session/teleport_client` |
| the connect replay | `coop/session/subsystems`, `coop/props/prop_snapshot`, `coop/props/snapshot_census`, `coop/session/join_seed` |
| the building pieces | `coop/building/building_enrol`, `coop/building/building_snapshot`, `coop/building/building_adopt`, `coop/building/building_join`, `coop/building/building_lifecycle` |
| the reconcile | `coop/props/join_membership_sweep`, `coop/props/pile_spawn_bind`, `coop/element/quiescence_drain`, `coop/creatures/kerfur_reconcile`, `coop/element/mirror_defer` |
| the pre-world set and the lanes | `coop/net/session_lanes.h` |
| tests | the two-peer join scenario, `harness/autotest/autotest_reloadchurn.cpp` (world-change churn) |
