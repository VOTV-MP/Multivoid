# Devices

## Purpose

The keyed things around the base that are not the workstation: doors and their keypads, the
light switches and the light groups, the garage, the appliances, the lockers, the security cameras,
the power panel, the wind turbine, the windows and the grime, the delivery drone, the woodchipper,
and the signal servers. Who owns each and how a peer's press reaches the others. The laptop and the economy the
drone serves (the balance, the shop orders, the coin gun) are in
[base-computer.md](base-computer.md).

## How it works

### One engine, one adapter per device

Every open-or-closed, on-or-off device rides one replication engine
(`coop/interactables/interactable_channel`, driven by `coop/interactables/interactable_sync`):
a key-to-actor index that heals itself, per-key dedup, a deferred apply with a throttled retry for
an instance that has not streamed in yet, echo suppression, and the connect snapshot. A device
family is an adapter over its engine wrapper (`ue_wrap/devices/`), a few lines each: doors, light
switches, light groups, container lids, the garage, the appliances, the lockers, the oven's repair,
the security cameras, the cargo lift (the base's elevator, `coop/interactables/cargo_lift`).

Each channel is sent at the verbs that write its state, which the script-body gate watches: every
live writer of a door's open state goes through `doorOpen` or `doorClose`, and of a light group's
`isActive` through its `runTrigger`, both sent by the host (`coop/interactables/door_state_verbs`,
`coop/interactables/lightgroup_verbs`); a symmetric device is sent by the peer whose verb ran
(`coop/interactables/toggle_verbs`, below), and the host relays a client's edge to the other
clients (an oven's repair and steps are not relayed: the host judges them, below). After the body the lane sends the state the call left; a send no peer can take (none is
world-ready) counts as made, since each joiner's snapshot at its ready edge carries the state. A
receiver resolves the instance by key and applies it, moving its lane's baseline so nothing
echoes. A write no verb makes, a save's load, reaches a joiner in the connect snapshot; a send refused
while a peer's connection goes is sent again each tick. No channel polls: a dev probe
(`channel_shadow_probe`) polls every indexed instance and logs a change the lane neither sent nor
applied as a `SHADOW MISS`, and sends nothing. A door is sent again where its swing ends
(`move__FinishedFunc`), for a swing that settles otherwise than it began. A hit pushes a door's leaves part of the way open (`door_C::addDamage`); after one that leaves the door at rest the host sends the two leaves' places when they moved (`coop/interactables/door_dent_sync`, `DoorDentState`) (Ghezra/Multivoid issue 63). A dent is the door's rest pose: every swing and the jam's shake end at a fixed pose and erase it, so a hit that starts a swing sends none, the swing's end makes the host forget the door's dent, and the shake's end sends the rest pose again (a jammed door sends no `DoorState`, so a client's copy never shakes). A client writes a dent as soon as its copy rests; otherwise it holds the latest dent of each door and writes it at its copy's own rest edge, or when the door index first holds the door. A `DoorState` received for that door after the dent erases the held dent. The drill is `door_drill_arm=dent|dent-swing|dent-join` (with `door_drill_door`): the host hits the shut door once and sends a drill marker with its leaves, the client judges its copy's leaves against them (`dent-swing` makes the dent reach a copy still swinging; `dent-join` adds a rejoined client, which the host sends a marker of its own once its snapshot is sent); `door_dent_send_off` (host), `door_dent_pending_off` (client) and `door_dent_replay_off` (host, the join replay sends no dent) are its red arms. `[?]` the join arm has not run on the rig.

The key is the game's own for the save-persisted instances and a portable identity computed
by both peers for the rest (`coop/element/portable_identity`): the game mints a random key per
process for anything the save does not keep, so a child actor is named by its parent plus its
component name (a synced creature with no key lends its element id, as a kerfur does its camera, `[?]`) and
a level-baked actor by its object name. Before that, half the doors, lights and containers in a world were addressable only by the peer that loaded them.

Two modes. A device that reverts on its own, a door that auto-closes or a light group the game
re-derives, is host-authoritative: the host's copy is the one that moves, and a client renders it.
A client's copy of a door moves only by the host's state: its own `doorOpen` and `doorClose` are
refused unless the door lane's own apply to that door is running them, so its autoclose, a creature
or a trigger on that machine cannot move it alone -- nor a creature mirror that overlaps a door as
our own code moves it. A client's copy of a light group likewise: its `runTrigger` is refused unless
the group lane's own apply is running it, so a switch pressed there, an eventer's flicker or that
machine's own breaker cannot move the group; the switch still flips, and its bit reaches the host
on the switch lane, whose replay of the press is what moves the host's group. The switch lane sends
a switch's `a` at its `use()`, the one writer of `a`, on the peer that ran it
(`coop/interactables/toggle_verbs`), the garage lane a garage's Open at its `runTrigger`, the one
writer of Open past the load, and the appliance lane an appliance's bool at its `actionOptionIndex`
(a faucet's, sink's, shower's, oven's and tape unit's toggle) or a server box's `visual` (the kerfur
Omega's call), the box lane a locker's `opened` at its `open` (its toggle's, a murder kerfur's) and the drone
console's at its `actionOptionIndex`, and the container lane a lid's `opened` at its `open` or `close`
(which its setup, grab, damage, padlock and resting swing, and a cremator's door, call), and the oven
lane an oven's `fixed` at its `fix()`, the repair widget's last step, which goes one way: the host's `fix()` sends it, and a receiver
writes it and repaints on 1, `fix()`'s work without its screen, and refuses 0. A client's `fix()` is held at its source, a script-gate PRE on `fix` that cancels it in an announced world and asks the host (`OvenRepairState`, action 1, after the client sends its steps again); the host's judge (`coop/interactables/oven_repair_judge`) runs the host's own `fix()` on a grant, and its edge sends the state to every peer, the asker included. The repair's first steps live on the repair screen each peer's oven owns: four bools for the screws a screwdriver took out and one for the lid, never set back and never saved. A peer sends a screen's mask when it gained a bit; a client's mask and its repair ask enter one ordered queue per sender on the host, which checks that the oven is one it indexes, that the sender's body is within reach of the oven's `switch_oven` box (400 cm and the authority's pose allowance; a sender with no pose yet waits for it, then is refused) and the game's order (a screw at any time, the lid with all four screws in the host's own record, the repair with the lid in it); steps on an oven already fixed are refused and counted, and a second repair ask is answered to the asker alone as already fixed. A granted step goes into the host's record, then its screen if one is open, and to every client but the asker; a receiver raises the bits its own screen lacks, and the connect replay sends a joiner the record of every unrepaired oven that holds a step (`OvenProgressState`, `coop/interactables/oven_progress_sync`); the wiring under the lid is random per screen and stays each peer's own `[RD]`. Trust line `[?]`: a client within reach may send all five bits and the repair at once and so skip the wiring minigame; the host passes none of it from farther, out of order or without the lid, and applies no pace check. A refused repair ask still awards that client's screen its `ovenfix` achievement, and a refused bit stays on a cheating client's own screen. `[V]` `coop/dev/oven_progress_drill` (`VOTVCOOP_OVEN_PROGRESS_DRILL=host|client|join`, both peers): each of three steps set on one screen stood on the other, and a joiner's screen held all five from the connect replay. `[?]` The arms `repair`, `reach`, `order` and `fixearly` (`coop/dev/oven_judge_drill`) judge the host's grant and its refusals, each at the event that settles it (a refusal counter, or the refused bit reaching the record) -- also `again` (a second ask is answered as already fixed) and `burst` (a full queue); the host's open-screen `quit()` and the no-pose wait have no arm; the reds are `oven_judge_off` (host) and `oven_repair_hold_off` (client).
A lid a player drags with the mouse (`mouseAssign`, bound to the player's `input_mouseXY` while the grab
lasts) is not a verb of this lane: the game leaves the lid in the dragger's `grabbing_actor`, so the
held-item stream carries its pose and the host relays it to the other clients. The game's own `Key` of a
lid differs between peers for most lids (a barrel's or crate's cap), so the pose and the release go under
this lane's key for the lid, the portable `mv_` token; a lid the lane files under its game Key (no portable
identity) streams under that key and is logged once, and one the lane has not indexed streams nothing and
is logged. The receiving side resolves a portable `mv_` key through this lane's index alone, and any other key through the prop key index first and this lane's index
(`interactable_sync::ContainerActor`) second; it parks the lid's mesh and follows the pose as it follows any
held prop. A lid with nothing to hang on (a barrel's or crate's cap) falls when it is let go, so the holder
keeps streaming its pose from its own copy, under the identity the hold streamed, until that copy is at rest,
and only then sends the release (`PropRelease`): the others follow the same fall, parked, and the release puts
the lid where it stopped and unparks it with no throw velocity, thrown event or whoosh. While the prop the lid hangs on (a microwave's body) is still under a stream on a receiver, the let-go lid stays parked there until that stream ends or the prop's copy has stood still for half a second, ten seconds at the most (`coop/props/prop_child_release`): the stream ends only when the body sleeps, which a body with a hinged lid may not do for minutes `[RD]` (`[?]` `coop/dev/child_release_drill`: a microwave's door let go beside an open stream; red `child_still_off`). At rest is the body
asleep, or within a quarter of a centimetre and a tenth of a degree of one pose for 30 equal reads (about half a second), so a slow creep is
not rest. The coast is bounded at ten seconds from the release: a lid that never rests (on a moving carrier, or jittering against
its limit) is released at its current pose and each peer's own physics takes it from there. A grab of another
item while a lid coasts sends the lid's release at once. A lid the lane has not indexed streams nothing, held or
let go. One limit stays: a second player who drags the same lid during the first one's coast makes two slots
stream one lid; the coasting peer, whose copy the other drag parks, ends its coast and sends its release, and a
receiver that follows the other drag applies nothing for it. A peer whose own player is dragging the same lid
does not apply the remote poses for it, whether its drag began before the stream or in the middle of it `[?]`.
Two players who take one lid at the same moment both drive it, and a receiver shows the hand that moves `[V]`.
The held-item broadcast never expresses a lid as a spawned prop. Mid-join: the game saves nothing for a lid
(a child actor is skipped by the save), so a joiner's lid spawns closed at its hinge default, and the connect
snapshot carries a lid's `opened` and nothing else. A closed lid is locked at that default on every peer and
needs no more. An open one rests wherever it was left, which only the host's copy knows, so right after the
snapshot the host sends each open lid's place (`SwingerRestPose`, under the lane's portable key), and the
joiner puts its copy there, with no velocity and still simulating, once the key resolves and its copy reads
open. A lid without a portable key is skipped and counted in the host's log line. A place that cannot be applied
yet is parked and retried once per index pass, and dropped by the lane's own rule for its parked states with one
warning naming the key. A lid a remote stream drives, or the joiner's own player drags, is left to that owner, and a stream or release that reaches a lid whose place is still parked drops the place, as newer. A
joiner arriving mid-drag or mid-coast gets the place, then the live stream, then the release.
`[?]` until the swinger drill has a two-peer proof.
A client's own press, hit or pry of a door never runs on its copy either: the
script-body gate refuses the door's entry verb there and sends it to the host
(`coop/interactables/door_verb_intent`), which
runs the same verb on its own copy, so the door's own body decides it once -- its power gate with
the blackout clause, a swing already moving, the pry. A verb that reaches the host before the
sender's body has taken its first pose waits for it, since the host measures the sender's reach
from that body. A pry is run only for a sender whose hand held a crowbar last (the prying crowbar
takes the held one as it goes in), and a hit only with an item whose swing the weapon table allows,
its damage cut to the most that swing deals. The cut is at those entry verbs rather than
at `doorOpen`/`doorClose`: every in-door caller reaches those two through the door's own event
graph, where a press cannot be told from a hit or a trigger, and a hit moves both leaves before it
ever reaches `doorOpen`. The host's door then closes by its own
autoclose, at the first of its five-second checks that finds its sensor list empty, and a client's
puppet counts in that list exactly when the client's own player counts in the client's own copy of
it. A device with no auto-revert (the garage, an appliance, an oven's repair, a locker, a lid) is
symmetric: any peer's edge is the state. The cargo lift is host-authoritative, because it has a writer of its own: its Blueprint reverses `dir` when its platform lags its attach point (a blocked platform), with no press. Its direction (`dir`) is the host's: a client's own press is refused and sent as the direction it wants, the host presses its own lift when that lift is not moving, the sender is alive and within reach, and the host sends the direction after a press and after its own reversal. A client presses a still copy to the host's direction and turns a moving one by writing `dir`, as the Blueprint does itself; its own copy never reverses itself (the gate refuses `ignore` there and undoes the flip), so an obstructed copy waits for the lag to clear or for the host's state. Each copy runs its own travel from the direction it is told, so a client's starts at its receive time and a joiner whose snapshot arrives mid-move runs the whole travel; the copies meet at the stops (`[V]` `harness/autotest/autotest_cargo_lift.cpp`: a host's press and a client's both move the lift on both peers, each peer's copy ending at the same direction and platform height; the red, cargo_lift_client_runs, says FAIL at the client's press; the reversal is `[?]`, no drill holds a platform back). A rider on the platform stood on a puppet that lagged it, whose capsule pressed the slab and made the lift's own block test reverse it; a pose now names the lift it stands on and the receiver rides the puppet attached to the platform (`docs/players.md`, `coop/player/pose_bases`; drill `basedmove_drill`: `ride` PASSes at the lift's stop and FAILs at a reversal, red `basedmove_base_off`) `[?]`.

### The cremator's lever run

The cremator is the host's machine. The host sends its `isActive` once, when the handle's travel
finishes (`handleLimeline__FinishedFunc`), and a client's copy keeps that as the state it wants and
drives its own handle to it with `useLever`, which it refuses for any call that is not the lane's own.
A start is driven only with the copy's door shut, and the lane never closes the door: the host shuts
its lid before it starts and the lid lane brings that to the copy. A copy that finds its door open
waits, says so once, and looks again at the door's own close. A client's press of the handle is
cancelled where it is made and sent as a `CrematorIntent` carrying the state it wants (the opposite of
what its copy shows); the host refuses a press that is out of reach, mid-travel, already so, or, for
a start, with its own door open, and otherwise pulls its lever.

The host sends the committed `isActive` at the finish and not a start at the press, unlike MTA, which
broadcasts the start of an act and confirms its end (`CGame.cpp:3196`, `:3373`): a start sent at the
press could show a client a run that the host's door check still turns back at the forward finish. The
price is a client display that trails the host's by about one handle travel plus the trip, on every
run `[?]`. Two windows follow from it for a joiner, and both converge `[?]`: a joiner that arrives
while the handle is reversing is told `isActive` true, drives forward, and reverses when the host's
finish arrives, so its display is wrong for about two travels; and in the cool-down after a run, with
`isActive` false and the fire still fading, it shows idle for up to ten seconds.

A client's copy of the machine acts on nothing. Its `addObject` is refused, so the copy collects no one and
holds no prop to burn or destroy: the burn a client's player takes is the host's machine's, delivered below,
and a burnt prop's destruction is the host's, which reaches the client like any destroy. The copy's door is
not opened by a player's use while the copy runs or the lane holds an on want for it (the host's door is
locked for the run; a client's is unlocked until the host's state arrives, so the window is the state's trip).
A press of the fuel valve is the host's (Ghezra/Multivoid issue 50): the client's press is refused on its copy and asked of the host as the cremator intent's action 2 (open) or 3 (shut), judged by the same reach and by the machine's own refusal while its handle moves, and the host sets its valve as the machine's own press does (`pouring` and `updPour`). The host's fuel, valve and nozzle follow the machine's own functions (`updPour`, `pourOut`, and `ReceiveTick` for the burn's add, which has no function of its own), each sending `CrematorFuel` (`coop/interactables/cremator_fuel`) when the valve or nozzle differ from what was last told, the fuel reached zero, an object's burn ended (the burning list shrank) with the fuel changed, or it moved five units (a client's gauge is a display); a joiner gets every cremator's. The copy shows the stream through its own `updPour`, and pours nothing (`pourOut` and `pouringTimer` refused). The can the host's pour fills is the host's record: its new number is the host's count (`item_contents`) and its record is published to every peer (`prop_save_data`) at the nozzle's edges, when the can is full, the valve shuts, the fuel runs out and every ten units between, so a client's stale record of it is refused, whatever the can's fuel was when it was dropped.
A client's pour from a can into a generator or a woodchipper is judged against the host's count of the can (`item_contents`); a local spend into a target with no host lane (a lamp, a torch) is given back to its can at the drop `[?]` (tracked: the lamp's fuel lane). The blow-out's fireballs (`spitFireballs_timer`, every 0.2 s while
the lid is open on an active machine) are refused on the copy too: a client sees none, and the host's are not
synced either, a host-only effect.
Until the host's forward finish its lid is still unlocked, so a client's own open of the cremator's lid in that
window passes the guard and reaches the host's lid, and the host turns the start back at the finish with its
open-door hint, as it would for its own player; the client sees nothing `[?]`.

A player burning in the host's cremator is hit on the host's machine, where the hit lands on the peer's
puppet and is refused like any hit on a puppet. The cremator's own call is delivered to the peer instead,
as a `CrematorHit` naming the cremator by its key (damage, or an ignite with the machine's fuel), and the
peer's machine applies it to its own player by the Blueprint's own split on its own health: ten damage a
hit, and the lethal one with the cremator achievement once that health is under ten. A hit whose
cremator the peer's machine cannot resolve costs the hit nothing: the damage lands with no source, counted, and
the counts are said once when the session ends `[?]`.

### Security cameras

A camera has two saved bits, each its own lane keyed by the lane's key for the camera (its portable
identity where it has one, else its prop key): `active` (the LED, the click, the laptop's camera
list and capture gate) and `isLight` (the spotlight, flipped from the laptop's camera panel). Both
are the host's. Besides a player's use, a wisp, the gray events, the cursed camera's night roll and
a save's load write `active`, and most of those are host-owned world systems, so the host's lanes
read both bits after a camera's `actionOptionIndex`, `upd` and `updState` and after the cursed
camera's tick, and send a change to every peer. A client renders what it is sent: the apply writes
the bit, then runs `updState` when the write turns a camera other than the cursed one on, which
plays the click, else `upd`, then repaints a laptop camera panel that has the camera selected. A
joiner hears one click for a camera the host has on that its save had off, and none for one that is
already on.

A client's own use of a camera and its press of the laptop's camera-light button are refused at
their bodies and sent to the host (`coop/interactables/camera_toggle_intent`). The host checks the
sender's reach, of the camera for the use and of any device showing the laptop interface (the base
laptop or a portable PC) for the light, and sets the bit to the value the sender wanted, so two
presses that race collapse to one change. A bit already at that value changes nothing and is sent
again to that sender alone, so a client whose copy diverged converges and its button is never dead.
The host's own open laptop panel is repainted after it performs a request. The cursed camera's tick
is refused on a client: the host rolls it. A camera whose key is empty, or the key its class carries
by default, is addressed by no lane: a client's press on it is refused and sends nothing, and a
cursed one's tick stays that peer's own. A client's copy of a wisp still switches that client's own
cameras off until the creature mirror stops running the wisp's world writes `[?]`.

### What is inside a container

A container's contents are not on the container. Every one of them reads from a single global per-peer array,
`saveSlot.GObjStack`, addressed by an index the actor holds alongside a cached volume. That array reaches a client once,
inside the join save-transfer blob, and never again on its own, because every verb that mutates it dispatches internally to
the Blueprint, where neither hook seam can intercept it and only the script-body gate can watch it
(`docs/coop-dispatch-visibility.md`). Without a lane of its own, a drone delivery landed full on the host and empty on the
client.

The seam is a gate on the Blueprint body of the add and take verbs, and it only marks the
container dirty -- it reads no arguments and takes no action, which is what makes it correct for
every caller. On the host the next sweep publishes the slice. There is no request the host could
refuse here: the gate fires at the body's entry, on the presser's own machine, and the item has
moved there before an answer from anywhere else could arrive. So a client's mirror of a shared
container is display only: its own add or take runs on the mirror, the watch forgets the applied
hash, and the host's next publication, or the truth it sends a refused ask, puts the mirror back.
A change a client really makes to a shared container is an act the host judges (`coop/props/container_act_*`). One client
slice remains, a thrown container's birth: the host built its copy empty from the throw, the contents are the thrower's, and
that slice is the one a host takes. It spends the author's arrival budget (sixteen a second); past it the slice waits in the
pen. The host refuses every other client slice after its header, never applies or relays it, counts it, says it once per
container, and answers the author with its own truth (at most one per container every two seconds and one per author every
half second, so a forged address buys no more than the floor). An accepted birth is relayed to every peer except the author:
echoing a peer's own state back would revert its newer local value.

Two things can arrive before they can be judged, and neither is refused for it. A slice whose container has not spawned
on this machine yet waits in a holding pen -- one entry per container, replayed until it lands, and dropped after thirty
seconds; while a join is streaming in that clock does not run, because contents normally arrive ahead of the props they
belong to. And a thrown container's first contents that arrive faster than their arrival budget allows wait in the same
pen, since they are the thrower's only copy. A client's pen is bounded per author; the host's own slices are not bounded.

A container that is thrown changes hands without either verb: the game rebinds the thrown actor to its old slot of the
thrower's own array, and the drop intent carries no contents, so the host's copy of a client's throw holds none of the
thrower's. That copy is a transfer in progress: it is not published, to a joiner either, until the thrower's slice lands. The
thrower ships its slice once the host's echo binds the container, retrying while its own slot is not readable; every slice of
that author for the container is the newest version of the transfer (an edit made while the first waited included) and is
taken without a base. Whatever the host put in meanwhile is kept beside it and the merged contents go to every peer, the
thrower included; if the two do not fit one slice the thrower's is applied alone and the host's records are dropped, with a
warning. A class that stocks itself when it binds no slot of its own (the fishing crate's fish) has its loot cleared on that
copy before it binds one, or every throw would give the stock again ([#84](https://github.com/Ghezra/Multivoid/issues/84);
`coop/dev/throw_drill`, mode `fish`, red `container_birth_stock`). A birth slice is taken unjudged but not unbounded: it
spends its author's arrival budget like an edit and, past it, waits in the pen rather than being refused, since it is sent
once. The pen holds eight per author (a ninth evicts the oldest, said), each author has at most 64 transfers in flight (its
own oldest given up past that), and the wait ends after thirty seconds or when the thrower leaves: the empty copy is then
published. A peer that joins during a transfer gets the container from the fan-out that completes it. A container the host
throws publishes its contents at the express, since the mirrors are born empty, retrying while its slot is not readable. A guest's ask to pocket or hold a container waits while its contents have not gone to that guest, or it would file the container empty (`container_contents_sync::OwedToSlot`; `kerfur_colour_drill` held, red `omega_red=box`) `[V]`; for a box another guest has just thrown the same `[?]`.

Applying a slice raw-writes the receiver's own array slot and then re-derives everything a setter owns through the game's own
verbs (the volume and mass recalculation, the display-name rebuild). The add verb cannot be the apply verb: it takes a live
actor and serialises it itself, so it cannot ingest a record off the wire; the overflow check is not called either, it ejects
contents.

Two boundaries, both fail-closed. Personal inventory is not this lane's business even though the same global array backs
it, so a container whose component is flagged as a player's -- or whose flag cannot be resolved -- is skipped: writing over
another peer's slice would wipe that player's inventory. And a nested container's own index into that array never travels,
since it names a slot in the sender's array: a slice ships it as -1 and, in its tail, the slot's own records
(`container_inventory::AttachNested`, three levels deep), and a receiver neuters an index it was sent too, since enforcing it
only on the way out would trust every sender to be this build. The receiver writes the records into a slot of its own array
(the one it gave the same container key before while it stands, else a new one appended as the container's own `Init`
appends one, `container_inventory::PlaceNested`) and points the record at it, so a client that takes a nested container into
its own inventory takes its contents too. `[V]` (`harness/autotest/autotest_container_gaps.cpp`: a disc in a basket in a
backpack taken through the backpack's screen by the client; before, the basket named no slot and the disc was gone; the
container join drill's parity, 281 containers on both peers, matched.)

A signal's photo (8.7 to 23.3 KB measured) rides its record on every path that carries one, each held to its own bound and
refused whole past it, never cut: a prop's own record (`prop_save_data`, 56,092 B), a container slice
(`container_contents_publish`, 56,100 B), the player inventory (`player_inventory_sync`) and a request that carries a record
(`prop_record_wire`: a put, a kerfur disc; 32 KB, raised from 4 KB so one photo fits). One photo fits every path; several
past a bound are refused with a log naming the prop and size, the contents or profile staying as they were `[?]`. `[V]`
(`autotest_container_gaps`: a 15.8 KB photo in a drive box filled by each peer; before, neither crossed; now both peers hold both.)

### Keypads and locks

A keypad is a typed buffer and a verdict, and the verdict is also the power it hands on to its pair
and its gated door. The host's copy decides. Every change goes through one of the keypad's own
verbs -- a digit, an open with its verdict, the scripted guesser, the set-new-code mode, a false
entry -- and the script-body gate watches them by name (`coop/interactables/keypad_verbs`): before
each body on the host the verb goes to every client, which runs the same verb on its own copy, so
the keypad's own chain plays its sounds and lands the same state; after it the state the chain
settled on goes too -- at the keypad's setActive, its pair's with it and the password in it; at a
digit or a reset that started no open -- and a joiner gets each keypad's state in its snapshot
(`coop/interactables/keypad_sync`), handed on to its pair and door where the host's already hold
it, so a door ends as the host's even when a chain ran after the host's save was taken. A client's
copy is written to that state whatever its own
replay met, but one that arrives while the copy's own replayed open, on the keypad or its pair, is
still in its 0.2 s wait is written at that chain's end, so it never lands under the tail that
reads the set-new-code mode and writes the pair. On a client every call of those
verbs is refused but the lane's own; a player's own entries -- a digit, the accept or cancel key,
the numpad's (told apart by the key, since the numpad's accept passes the copy's own verdict), a
keycard's swipe, a pass changer -- go to the host as an intent, and the host runs the verb on its
copy, judging a submit against its own password. A digit clicked on the keys needs the light's power
on the presser's own copy, as single player's click does, and a client's copy holds the host's
light power, since a client applies the host's canonical through the panel's own buttonsVisibility,
whose tail runs setPower once the panel is enabled and its generators read whole: a client's clicks
stop in a blackout and come back with the power. The entries run in order, and the next one waits
while the host has no body for the sender and while the keypad's open is in the 0.2 s tail that
clears its buffer, so none is lost to either wait (a full queue still refuses). A keycard's
verdict is taken only while the sender holds a keycard. An accept unlocks a door; opening it is
an ordinary press of the door.

### Power, turbine, windows, grime

The power panel's five latched breakers have one author, the host (`coop/world/power_panel`). A press on any peer, a
lever or the laptop's breaker page, runs as its prediction, and a client's reaches the host as the breakers it flipped,
caught where the panel's own apply runs. The host takes presses in arrival order, a few a second, from a presser within
reach of the lever or of the terminal it worked the page through (the laptop, or a portable PC); it runs a lever press
as the game's own press by the presser's puppet, tutorial gate and click included, and applies a page press's flip,
whose wait the presser already served. That wait can outlast the stay at the terminal, so a client also tells the host of the click: the host judges reach then, and takes that breaker's later press through that terminal from anywhere, once. It sends every peer the breakers and the panel's lockout with the last press it
took from each, and a refused press to its author alone. A client puts its own untaken presses on top and runs the
panel's apply only when that differs from what its panel shows, so each machine's own setPower drives its base: the
desk's units, the laptop, the lights, the servers and the sockets follow the grid everywhere. The desk virus's 60 s
lockout runs on the host alone: a client refuses its own, switches its servers off as the host's lockout starts, and as
it ends switches them on with the calc breaker and plays the turn-on cue. The generators behind the panel wear on a 30 s
decay tick that rolls its own dice; the host runs it, and a client refuses its own tick, break, wear and fullFix at the
body. The host sends every generator's row after the outermost of its generator verbs and its Activate presses, so a
break's rows follow the blackout canonical it produced; a client runs the same edges from the rows and then puts its
breakers back to the canonical, since a break's own blackout rewrote them (`coop/world/power_grid`). A client's player
acts on a generator as ops: its Activate press and its upgrade install run on the client first and are reconciled like
the panel's presses, and its hit is the host's to run, with a held item that swings. The host takes an op from a player
within reach, in the player's order, and judges an Activate press on its own copy of the repair puzzle, branching as the
button does: a broken generator is mended, a whole one serviced. An install rests on the upgrade its insert spent: a
world upgrade the host saw that player destroy beside the generator, or, for one taken out of the inventory (the hold
slot's own actor, whose destroy reaches no one), the upgrade the hand lane says that player's hand last held, one use a
hold (`coop/player/hand_spend`), the world one recorded by `coop/world/power_upgrade`: an install without one is
refused, and one refused after it, the second of two players at a generator's last free place, gets its upgrade back
where the player stands. An upgrade from the hold slot is announced to the host as the generator's insert begins, before
it spends the upgrade; a request the hand lane never counted is the client's loss, as for the fuse towers below. A
repair, the host's of a client's press and a client's of the host's rows alike, runs as the game's repair with the
puzzle solved followed by the Activate route's turn-on at the generator and its completion trigger. The puzzle crosses
in the rows (`coop/world/power_puzzle`): its targets are the host's rolls, which a client never makes, and its values
belong to the one player inside the panel (the device lock). That player's knob, switch and rotator inputs run on its
client first and reach the host as values, taken in its order, so a press follows the inputs it rests on; every peer
draws the host's puzzle with the panel's own setters and moves, and a joiner gets it with the rows. The wind turbine's
heading integrator is not saved and chases the synced wind at a degree per second, so the host mirrors six driver floats
about once a second and the turbine's own tick interpolates (`coop/interactables/turbine_sync`). The base window's dirt
and the wall grime are monotone: a wipe only lowers them, so each peer broadcasts a decrease and the receiver keeps the
minimum, and two peers wiping at once converge with no oscillation (`coop/interactables/window_sync`). Every grime decal is an element of the host's (`ElementType::Decal`, `coop/interactables/grime_decal_host`): decals at one place hold different values, since a sponge's sphere lowers each by its own class's strength, so neither a place nor a value names one, and the host gives each decal an id when it first indexes it. A client is told each id in a `DecalBind` (class hash, the location's float bits, the orientation, the host's value, how many decals of that class stand at the place), in a paced drain from its world-ready edge and live after it, and hears no change for an id before that id's bind (`coop/interactables/grime_decal_drain`). It binds each id to the unbound decal of its own world at that class and place, taking the one turned nearest the host's where twins share a place, and a pending id takes the first suitable decal that enters its index (`coop/interactables/grime_decal_client`). Once the host's drain-done is applied and a full scan pass that began after the client's announce has completed, the client destroys each decal no bind took and the host cannot have kept (one the host ended after its save was cut, or born and ended during the drain), once per world; it destroys nothing when the drain is incomplete or most of its rows found no decal, and says `grime: sweep drain=<rows> pending=<p> candidates=<c> destroyed=<d>` either way `[?]` (built, not yet run). Every later message names the id and its generation (`GrimeChange`: `kFall`, `kEnd` and `kAnswer` from the host, `kAsk` from a client). A decal that ends on the host (cleaned or repaired past zero, or a gasoline decal burnt out) goes out as `kEnd` of its element, to the slots that hold its bind, and the client destroys the decal bound to it, as the game's clean does below zero `[?]` (the grime twin drill, `harness/autotest/autotest_grime_twin`, is built and not yet run). A decal has no syncer, so a client's grime fall is an ask the host judges (`coop/interactables/grime_judge`) and the host does not relay it: the client's own verb runs at once on its copy and the lane asks; the host grants it when the sender's hand holds a sponge of any kind on a decal, metered at its class's own strength, or a pressure washer (`prop_waterShooter_C`, whose thrown `prop_sponge_p_C` drops clean where they land) within the range a drop flies, metered at the base sponge's strength, or a wall fixer or its cheat variant on a crack, flat `10`, within the tool's trace, its overlap and the decal's box (the authority's pose allowance included), or when the host is itself raining on a decal the rain washes (not `resistRain`, no roof over it, within the rain's radius of the sender, once per the rain's own 2 s period per decal), cuts a grant to one call of the game's own fall (a soaped sponge's `strength * 2 * 4 * 1.2` times the decal's `cleanStrength`, the `strength` read from the held class's default object: `1.5` for the base sponge and `prop_egnops_C`, so `14.4`; `2` for `prop_poo_C` and its child; `3` for `prop_sponge_solto_C`; `6` for `prop_sponge_bucketPour_C`; `100` for `prop_sponge_mega_C`, so `960`; the rain's `2.4` times it; the fixer's flat `10`), lowers its own copy only after the grant, and sends the fall to every slot that holds the decal's bind, the asker included; a cut or refused ask on a known decal is answered to the asker with the host's value (`kAnswer`), one naming no decal gets no answer, and a client's end (`kEnd`), which only the host sends, is refused at the receive boundary. A client holds every destroy of a grime decal: a pre hook on the native `K2_DestroyActor`, armed for a client in a session, refuses it unless it is the lane's own apply of the host's end or the spill lane's own removal of a client's spill. What destroys one is `clean` below zero (a sponge's stroke, the rain's call), `wallFixer_fix` below zero and a burning gasoline decal's fuel running out; no other Blueprint does. A destroy inside the first two is a fall the host judges, so the lane writes the held decal to zero and asks zero, the host destroys at a granted zero and its end of play sends the end to everyone; the burning one is no ask, the host's own fire decides, and a queue the rain pass overflows is answered with the host's value, decal by decal. Trust line: a client with a sponge within reach may lower a decal a sponge can, a step per ask, as fast as its queue (128 decals, a budget of 48 asks a second served each tick) lets it; the step is the held kind's own, set by the class the client's hand record names, so one ask ends a decal when that kind's step covers the decal's dirt (the mega sponge's `960` times the decal's `cleanStrength` does, every other kind's step is `strength * 9.6` times it); it cannot clean from beyond reach or with an empty hand (unless it rains on the host), or end or keep a decal for others by its own destroy. The destroy hold fires inside `clean`'s own call and inside `wallFixer_fix`. The arms `grime_last`, `grime_far`, `grime_notool`, `grime_gone`, `grime_fast`, `grime_rain`, `grime_dry`, `grime_joinleak`, `grime_mega` (a mega sponge's one stroke is granted to the decal's end), `grime_stale_gen` (an ask under another generation of a bound decal's id is refused and counted) and `grime_measure` (`coop/dev/hostile_drill_grime`) judge it, with the reds `grime_hold_off`, `grime_rain_open`, `grime_sponge_base` (the mega stroke metered at the base sponge's step, cut), `grime_gen_off` (the stale ask granted) and `grime_role_check_off` (the client's end reaches the judge as an ask). The save replay's deletes are no end of a grime element
(`docs/join.md`, world load).

A spilled liquid is the host's (`coop/world/spill_sync`). A coffee cup tipped or flung fast, beer, wine and a gas
bottle spill through a `grimeProjectile_C` that flies and leaves its grime decal (`grime_coffee_C` and the rest)
where it meets a surface, so each peer's own flight would land somewhere else. The host sends each decal its
projectile leaves, with its transform, its decal's random turn and its dirt (`SpillState`); a client makes it at that
transform, so the host's element for it is bound by the same class and place on both, and a partial wipe crosses as any decal's does. A client
removes a decal its own projectile leaves; when the liquid was in its player's hand it sends the decal first
(`SpillIntent`), and the host checks its class and that it lies within 15 m of the sender, makes it and sends it back.
A spill wiped away ends as any grime decal does: the host's element for it ends and the end goes to every slot that holds its
bind, and a client's wipe is an ask the host judges within reach. Blood rides the same lane, without a splash: a bleeding body's drops and the blood event's marks (Ghezra/Multivoid#38), and a monster's or a body's own `grime_blood2_C` (the killer birch, a falling body, the meat eater, the killer Kerfur, the angry Erie flesh), whose client copies' marks are removed. The oil prank's stains (`oilStainSpawn_C` leaves a `grime_oil_C` under it once nobody has looked at it for a second) ride it as a body's blood does `[V]` (`oil_drill`). A poo's splat rides it too: a `prop_poo_C` leaves a `grime_poo_C` where an impact over 25 strikes it and where a player steps on it (the step also slips that player). An impact's splat is the host's, sent without a splash, and a client's own copy's is removed; a client's own step is marked on the scope of the poo's `steppedOn` body (the script gate unwinds it on every path out, and only the client's own player's step is marked), so its splat stays where it stepped and goes to the host as its bleeding would. The spill drill's steps G and H (`harness/autotest/autotest_spill_world` and `autotest_spill_poo`, reds `world_blood_off`, `poo_lane_off`, `poo_step_watch_off`, and the rejoin's `blood_replay_off` and `spill_class_load_off`) are built and not yet run `[?]`. The decal classes the lane carries are a fixed table (the four liquids, the fallen leaves, `grime_blood2_C` and its drip, `grime_poo_C`, `grime_oil_C`), each row the class's `/Game/objects/<class>.<class>_C`, compared without case, and the table is an allow-list: a name outside it is refused and counted, on the host's intent path and on the client's word path, before any search or destroy, whatever this process has loaded. A class of the table that this process has not loaded (a poo's splat on a machine that has met no poo) is asked of the object index after a drain, else loaded once from its row and pinned; a load that found nothing is not tried again, and a class loaded but not yet visible is asked for again at the next word. A refusal is counted by kind and said once per window with its reason. A client's intents are bounded on the host, each kind by a token bucket per slot that every intent spends before anything is searched, loaded or made, a refused one too: marks 12 at once and 8 a second (a bleeding body drops at most every 0.25 s and a step's splat comes once a stride), spills 16 at once and 16 a second (a bottle's whole pour left 7 to 10 decals); an intent out of reach is refused and counted, and for a poo's splat a live poo within 4 m of it is needed. A poo's splats are counted apart from blood; the host's world blood and poo splats keep a record of their own, so a bleeding body's drops never push them out of a joiner's replay. Fallen leaves ride the same lane: the wind's timer has every `autumnLeafSpawner_C` trace a random spot and spawn a `grime_fallenLeaves_C` there on each machine, so each peer grew its own; the host's go out as its spills, without a splash, and a client's own are removed `[V]` (`coop/dev/clean_drill`'s `leaves` arm, build 4be79d00, three peers: the host's 3 leaves stood on every client at the host's places and none of a client's own; with the leaf lane off all 3 of a client's own stood on it alone). The leaves have a pending list and a record for a joiner's replay of their own, so a wind burst neither goes untaken nor pushes a spill out of it, and a leaf's end is the grime lane's alone `[?]` (the `leaves_join` arm, a client rejoining after they fell, is built and not yet run). A spill that just landed carries its splash: every peer whose own flight did not land it plays the
game's `water_splash_Cue` there, as the projectile does at its hit, and a replay plays none. A copy lies at the host's
own floats, so a peer keeps one spill per message and checks only a replay against a decal already there; a bottle's
pours land a millimetre apart and stack. A world cup or bottle does not spill on a client, whose copy of a food is
parked; a gas bottle spills only as it breaks, which the host decides. A beer or wine pours on its tick while it is open
and upside down, and each pour plays `fuel1` beside the bottle on the peer that pours it; the lane sees the pour as its
projectile is born, with the `size` of 1 a pour writes (a break leaves the class default, 5, and plays no pour), so the
host sends each of its pours (`SpillPour`), a client sends one from a bottle in its hand (`SpillPourIntent`) for the
host to play and send on, and each peer that did not pour it plays it at the bottle. Water from a bucket leaves no
puddle: the game's pour (`prop_sponge_bucketPour_C`) flies, puts out fires and cleans what it meets, then ends
`[V]` (`harness/autotest/autotest_spill.cpp`, twice: a host cup spilled and on the client at its place with none of
its own and its splash heard; a partial wipe each way, 100 to 76 and 76 to 52 on both; the host's wipe and the client's;
an opened beer (7 and 8 decals), an opened wine (10) and a broken gas bottle (1) on their head on the host, every decal
on the client at its place and none of its own; a cup in the client's hand spilled, made by the host, its splash heard
there and back on the client once; the host's 16 bottle pours all heard on the client and a pour of a beer in the
client's hand heard on the host; the client killed and rejoined, all 40 and 41 live spills there, none twice).

The base's bay window is not one of those: its dirt is a 1645x512 render target, so there is no scalar to compare, and every
draw on it is the host's, in one numbered stream. A pre hook on `UCanvas::K2_DrawMaterial`,
which first compares the calling frame's class with the window's, reads each draw the host's window makes (the splotch its timer
rolls, any sponge's dab, the replay of a client's dab) and the host sends it in seq order as `WindowDraw`; a client draws it through
the window's own `Canvas` event. On a client the window's own timer and every draw but the dab of a sponge its own physics owns are
cancelled; that dab stays on its canvas, goes to the host as `WindowStroke`, and its echo in the stream is skipped. The window's
picture, the game's own `getCode`, carries the stream position it reflects as the revision of kind 3 of the object-content lane: a
joiner is sent it at its world-ready edge, a client that sees a gap in the seq asks for it (`WindowWant`), and until it lands the
stream's draws wait. It is drawn into the window's own `Canvas` session. Never `setDraw`, `endDraw`, `setCode` or `dirty` from
outside: an outside `endDraw` (`setCode` runs one of its own) deletes the world canvas the game's own next dab draws into
(`coop/interactables/window_draw_stream`, `coop/object_content/kinds/window_grime`, `ue_wrap/devices/window_canvas`).

### The fuse towers

Each of the three coordinate towers can break, and a broken one blocks the ping. A tower's state is
its broken flag, eight fuses (empty, good or blown) and a lights-out puzzle, and its panel, on a
platform up the tower's ladder, opens on a montage and carries a lever that runs a timeline. The
tower rolls its dice in one function, `Scramble Radar Dish`, which blows a good fuse or, with none
left, scrambles the puzzle and breaks the tower; three callers reach it -- the decay timer the
generators' saboteur runs, an explosion nearby, and the tower's own load when it was saved broken
-- and the lever's end judges the puzzle. A client refuses both at the script gate on every route,
its world's load included, so the host's world is the towers' only author
(`coop/world/fuse_tower_ops`). The host reads its towers each tick and sends every tower's row
whenever one changes (`coop/world/fuse_tower_rows`); a client applies each change as the tower's
own graph makes it: the painters for the state, `solvePuzzle` for a repair with its success sound,
`moveLever` for the lever, and its own retract for the panel once its own montage is idle; a press,
a pull, an insert and a failed lever play their own sounds. The lever's end, refused on a client, is
what would clear its moving flag, so a client takes that flag from the row. A client's press of a
puzzle button, the lever or the panel's retract is refused and sent to the host, which runs the
tower's own use with the look-at answered and then gives its own player's look-at back. A pull or an
insert moves a fuse into or out of the player's own hand, so the client's own game makes it and
claims the slot. The host takes a pull when its copy has the panel open, the lever at rest and that
fuse blown, and an insert when the slot is empty and, above the two easiest difficulties, that player
spent a good fuse on it; it refuses one otherwise, answering in the rows to the
sender alone, and a refused pull's fuse is taken back out of the puller's hand, a refused insert's
fuse given back where the player stands. A press or a lever the tower's own gates would ignore on the
host's copy is refused the same way, and a dead player's acts are. Every act is judged within reach of
the part it acts on, in the player's order, at a few a second.

The spend is one of two things the host saw. A fuse lying in the world that the player grabbed is a world
prop, and its destroy at the insert reaches the host, which counts it as a spend at the tower within reach of
the player. A fuse taken out of the inventory is the hold slot's own actor, the player's expression and never a
world prop, so its destroy reaches no one; for it the host asks the hand lane, as it does for a toolbox's use
on the ATV (`coop/player/hand_spend`): the hand's last held class must be a fuse and the hold the lane numbers
must have its one use left. The judgement is made as the request arrives, after the hold it was sent from is
applied if the lane's pace still owes it, and goes with the request through the queue; an insert the hand paid
for also burns the world spend beside it, so one fuse is one credit. The client announces a fuse from the hold
slot before its claim leaves, even when it was picked up and used within one tick. The host cannot see the
inventory: a client that announces a hold and keeps its fuse is taken once per announce, at the hand lane's own rate.
A request the lane never counted is the client's loss, reached by an honest client only through a same-tick swap of
two identical items or a hand that outruns the lane's budget and its debt; a counted one the host refuses, or loses to a leaver, is given back.

The radio tower is the second kind (`coop/world/fuse_tower_kind` holds what differs between the two). It
is one actor, the gamemode's `radiotower`, and the drone's shop run reads its broken flag on the host, so
a client's own break or repair that stayed on its own copy left the order flow judged by the host alone.
It has the same fuses, a lights-out puzzle on a torus of up to 5x5 cells, a confirm lever whose forward
end judges the puzzle and one `animation` flag that gates every use, and no panel; its second lever, the
reset lever, re-rolls the tower. Its one roll is `scramble` (the decay timer, an explosion nearby and the
reset lever all reach it), refused on a client with the lever's judgement, so the host is its only
author. Only its fuses are saved: it loads whole and rolls nothing at load. Its row rides the same
message: the confirm lever's two bits are its timeline's (running, and running forward), the reset
lever's one is new, and a client starts each lever's timeline once when the host's row first has it
running, takes `animation` from the row, and repairs through `completeMinigame`. A client that is shown
a fuse blowing or the tower breaking raises the console's "Radio tower has been damaged!" and "is
down!" alert by hand (the handler the host's broadcast would call), never for a tower's first applied
row, since the handler also wakes the player. A client's press of a puzzle button or of either lever is
sent to the host when its own copy is broken and idle; a whole tower answers with its own hint on the
client. The host takes a pull of a blown fuse when no lever runs, and an insert on an empty slot with
a spend behind it, as the coordinate towers' are. At
the two easiest difficulties the game keeps the held fuse and the insert solves the puzzle (the radio
tower also writes the slot, the coordinate tower does not): a client's insert there is refused at the
gate and sent to the host like a press, which judges reach and the slot on its copy and runs the solve,
its rows answering. No spend is asked, since the game spends none, so a client holding no fuse can
solve an easy tower. A client keeps the host's last row of each tower and applies it when that tower
resolves, looking it up again once a second meanwhile; a tower's first applied row is silent in every
sound, and a tower that is another object than the row last went to starts over as a first row. The
radio tower regenerates its puzzle and fuses at construction and at BeginPlay, so a client watches both
generators and puts the kept row back onto the tower after each.

### The drone

The delivery drone is one host-simulated actor: its flight is a fragile per-tick integrator, so the host streams its
transform, stamped with its send time, while it moves and its state as it changes. The client stops the drone's tick and
physics (a touched body spun between writes) and plays the poses back a little behind the host's times, as late as the link
needs, so late or bunched poses do not lurch, and the cargo it drops rides the ordinary prop lanes
(`coop/interactables/drone_sync`). The client's stopped drone never runs the host's unhook, which hides the sack it draws, so
it shows or hides its copy's sack mesh on the host's `hasSack` `[RD]` (the fork's log probe; judged on this build by arm 5 of `coop/dev/dronesack_drill`, once run). Nor does it bend the drawn sack by its body's swing, so the mirror does (`DriveSackSway`), else the sack is drawn as streaks. The drone's sale runs on
the host only, which is what makes selling into it the one economy path that credits the group correctly.

The garage console calls and sends it. Its one action option dispatches on what the presser is
looking at -- the keyboard runs the drone's own call-or-send verb, the other face toggles the
drone's leave timer and clicks -- and the console holds its drone as a level reference, so every peer's
console points at that peer's own drone. A client's press therefore reached a mirror whose flight
tick is suppressed: nothing moved and nobody heard about it, which is why only the host could work
the button. The client now refuses its own body at the script-body gate and sends the press. The
console carries no identity to name, so the host takes the console of its own world that the sender
stands at, re-tests its own copy of the lid, then runs the same verb, so the flight starts on the
machine that owns it and arrives on the stream that already carries it
(`coop/interactables/drone_call_intent`). A press that reaches the host before it holds the sender's
body, from a joiner who presses at once, waits for the body rather than being refused, as the
door-verb, keypad and container lanes wait. The leave-timer face rides the same lane: the host flips
its own drone's setting, which every peer's copy takes from the drone's state stream, and the console's
click plays on the presser's machine and on the host. The drone's own menu takes its sack off (action 7): a client's press is sent as the same intent, the host runs its `dropSack`, and no client's drone hangs one. `[V]` (`guest_acts_drill`)

### The woodchipper

A woodchipper keeps its fuel (0 to 100) and whether it is on. A gas can fills it through its `gascanFuel`, its button
flips it on or off, its own tick burns fuel while it runs and switches it off at 0, and a prop that enters its intake
box is destroyed and chipped into a garbage clump. Each of those ran only on the copy it happened on, so a client's pour
or press never reached the host, whose copy the save keeps, and a host's never reached a client `[V]`. The host's copy is
now the machine (`coop/interactables/woodchipper_sync`, `coop/interactables/woodchipper_gate`):

- A client's copy is refused its tick and its intake at the script gate, as the foods' and the plants' ticks are; the
  host's copy eats, destroys the prop through the prop destroy path and drops the clump `[?]`. A client's held or thrown
  prop is a host copy its drive keeps unsimulated, which `canChip` refuses; at the overlap's resume the host sets it
  simulating while the chipper is on, idle and fuelled, and the chipper takes it `[V]`; a refused copy is set back `[?]`. The chip's loop sound and blade animation, which the host's intake starts and stops through `chippingSnd`, reach every client as EventCue 137 and 138 and run on the copy at that place (`coop/interactables/woodchipper_chip_sync`); a joiner is sent 137 for each chipper that is chipping at its world-ready (`chipping && active`, checkActive's own argument), and a cue whose copy is not there yet waits for it `[?]` (drill arms `chipper`, `join_chipper` of `coop/dev/event_cue_drill`).
- Every change of the host's chipper is announced by the game's own `checkActive`, and by the button's body for a press
  at fuel 0, so a watch on each sends the chipper's fuel and on/off at once, one message per changed chipper per tick. The
  burn is the one thing nothing announces: while a chipper's fuel moves it is read and sent once a second. A client
  writes both onto its copy and, when the on/off changed, runs the game's own `checkActive` on it, so the copy's motor and
  its sounds start as in single player `[?]`; a state for a chipper it has not resolved yet is held, the newest per key,
  and the held keys are retried when the prop index moves.
- A client's pour runs on its copy as the game wrote it (its can drains and sounds), and the fuel the copy gained is
  sent to the host; its press of the button is refused on the copy and sent as the state it wanted. The host judges each
  (the sender's world, the chipper by key and class, a living sender, its reach, a bounded queue and rate, the gas can
  in the sender's hand and the room in the tank for a pour, the state wanted for a press), adds the fuel it has room for
  and runs `checkActive`, or runs the game's own press with the sender's puppet as the player, inside the requester
  feedback scope, and answers a refused intent with the state, to the sender alone, whenever it can name the chipper (a
  key that names none has no state to send). A client can refill a chipper to full on demand, at the intent budget of
  four a second; it cannot overfill it, and no gas can drains but the one in the client's own hand `[?]`. A can carried by the grab bounds a pour by the host's own copy of it, and a can in the hand by the tank's room alone, since the host holds no number of a held item's own (`hand_item::CarriedGasCanContent`). A gas can is any class of the plain can's line (big, full, mini, funny), in the hand or carried by the grab; a can whose class the host has never loaded (one in no world it holds) is refused, since a host never loads a class a client names `[?]`.
- At a joiner's ready edge the host sends every chipper, its fuel and switch (the class is not carried by the generic prop record), and the prop a
  chipper took or left is the ordinary prop state, no flip pending. A mid-chip chipper shows no chip animation or sound `[?]`.

`[?]` until the drills run (`autotest_woodchipper.cpp`, the `woodchipper_drill` row; `autotest_chipper_feed.cpp`, the flip).

### The computer and the economy

The base laptop (its tab and inbox), the shared balance, the upgrade levels, the shop orders, the
coin gun and the floppy slot are in [base-computer.md](base-computer.md). They ride the engine
above and the drone's host-only sale.

### The signal servers

A base runs dozens of signal boxes, and the game breaks them on its own timer and on world events: lightning, damage,
triggers, the desk's virus. Three verbs write a box's state -- its break, the virus's typed break and its fix -- and the
script-body gate watches all three by name. A client refuses every one of them through its whole connected session, since
each break is a world event the host's own game makes, and its player's own repair -- the fix the gamemode's repair widget
calls when the minigame succeeds -- goes to the host as an intent, which the host runs on its box when it is broken and
within the player's reach, answering a refusal with its state to that player alone. The widget's points are the shared
balance's, so a client's own credit from the widget is refused and the intent carries what the reward reads (the lol mode
and the solve time): the host pays the repair (15, or 50 in lol mode, nothing for a box broken by damage) and a record under
its own best time (30, or 100) in the same step as the fix, and a repair it refuses pays nothing. The lol mode and the solve
time are the client's report, which the host cannot check: a time under a second settles no record, and the host's best
rides the server row to every peer, so each widget judges a record against the best the host pays from. The repair count
stays the player's; the points total is the host's, its payment counting it. A box is named on the wire by its id, a hash of
its save key, over the live farm (`coop/interactables/server_farm`). The host polls each box's broken and damaged flags, the
repair type its break rolled, and the farm's three totals on the gamemode, broadcasts a change, in pages, at once after a
repair and within a second otherwise, and a client writes the flags and the type and calls the box's own re-skin, which is
notify-free and so repaints without firing the notice a real break fires. The farm, the verbs, the label, the break state
and the repair widget resolve in one engine wrapper (`ue_wrap/devices/serverbox`); the lane beside it owns the wire half --
the pages, the poll, the repair intent and who may author any of it (`coop/interactables/serverbox_sync`). The desk's Server Alert alarm rings on the host, which alone breaks servers; EventCue 182 rings each client's console, and a joiner hears none that rang before it `[V]` (`coop/dev/console_drill`, its alert part; reds `server_alert_cue_off`, `server_alert_ring_off`).

The settings screen's three repairs of the whole world are the host's: a connected client's calls of
`dish_C::respawnServer`, `ui_settings_C::deleteErrors` and `ui_settings_C::deleteWalls` are cancelled at the script-body
gate and it is told so in one line (`coop/interactables/world_repair`), while a host alone gets the game's own work. A
respawn is not sent as such: the server row and the discs are polled and carry the new boxes under their old keys, and the
host sends the upgrades once after a press `[V]` (`coop/dev/dish_server_drill`, two players and a host alone).

A box also takes up to three physical upgrades, a count of its own that its break dice weigh. A player installs one by using
a held upgrade on the box, which destroys the upgrade, and takes one out with E at the box's upgrade bay, which hands a new
upgrade over; both run on the machine of the player who acted. The two verbs are watched on the box's class at the
script-body gate, and each sends what its body changed: a client sends the host an install or a take-out, naming the box by
its id; the host applies it within the game's own limits, re-meshes the box and sends every box's count, in pages, which
every peer adopts. An op that lost a race goes back to its author with the counts -- a refused install is refunded by an
upgrade the host spawns at the box, a refused take-out's upgrade is removed from its author's hand -- and a joiner gets
every box's count at its world-ready (`coop/interactables/server_upgrade_sync`).

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a door, a light group | the host | each is sent at its own verbs; a client's own door verb is an intent the host runs, and its own group writes are refused |
| a security camera's `active` and `isLight` | the host | each is sent after the camera's use, `upd` and `updState` and the cursed camera's tick; a client's use and light button are intents the host runs |
| a cremator's lever run (`isActive`) | the host | sent when its handle finishes; a client's copy keeps the host's want and drives its own handle to it, its own `useLever` is refused, and its handle press is an intent, carrying the state it wants, that the host judges and runs |
| a light switch, a lid, the garage, an appliance, an oven's repair, a locker | any peer | symmetric state edges, relayed |
| the power panel, the generators | the host | a client's press, repair, service, upgrade install and hit are ops the host takes from a player within reach; the host sends the breakers after its panel's apply and every generator's row after its verbs |
| a keypad | the host | its verbs replayed on every client and its settled state after each chain; a client's own entries are an intent the host runs |
| the fuse towers (the three coordinate towers and the radio tower) | the host | a row per tower whenever one changes; a client's presses are intents the host runs, its fuse pulls and inserts claims the host takes or refuses |
| the turbine | the host | six floats a second |
| a window; the grime | a window: any peer, minimum wins; the grime: a client asks, the host judges and sends | monotone decreases, a grime grant one step |
| a spilled liquid's decal | the host | a client's spill from its hand and its wipe are requests |
| the drone | the host | a timed transform stream; the client's tick and physics off |
| a woodchipper's fuel and on/off | the host | a client's pour and press are intents the host judges; the host's state when it changes and every second while its fuel moves |
| the robot cleaner (`prop_roomba_C`, and the MX cleaner `prop_roomba_mx_C`, which runs its graph) | the host | it drives by physics, so a client refuses its tick and pickup at the script gate; the host watches `use` (the switch's press and the save's load both end in it), sends each change of `active` as `RoombaState` and claims the drive while it runs, so copies follow the pose stream; a client's press is a `RoombaIntent` the host judges by reach; a state that outruns its copy is held until the bind, and a joiner gets every cleaner's state at its ready edge (`coop/props/roomba_sync`) `[?]` (`harness/autotest/autotest_roomba.cpp`, `roomba_drill`) |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `DoorState`, `LightGroupState` | the host to all | a key and a state |
| `LightState`, `ContainerState`, `GarageDoorState`, `ApplianceState`, `LockerDoorState` | each peer, relayed | a key and a state |
| `DoorVerbIntent` | a client to the host | a door's key, the verb, a hit's damage |
| `CameraActiveState`, `CameraLightState` | the host to all | a camera's key and one bit |
| `CameraToggleIntent` | a client to the host | a camera's key, which bit, the value wanted |
| `CrematorState`, `CargoLiftState` | the host to all | a cremator's key and its lever run: on or off; a cargo lift's key and its direction |
| `CrematorIntent`, `CargoLiftIntent` | a client to the host | a cremator's key and the state the press wants: the handle was pressed; a cargo lift's key and the direction its press wants |
| `CrematorFuel` | the host to all, every cremator to a joiner | a cremator's key, fuel, valve and nozzle, on the machine's own `updPour`, `pourOut` and burning tick (a can its pour filled is its own record) |
| `CrematorHit` | the host to the victim | a hit on that peer's player: damage with a cremator's key, or an ignite with its seconds (a fire's and a burning wisp's have no key) |
| `KeypadState` | the host to all | a verb the host's keypad ran, or the state a chain settled on: the buffer, the verdict, the set-new-code mode, the password, and whether the chain handed the verdict on |
| `KeypadIntent` | a client to the host | a keypad's key and the entry: a digit, a submit, a cancel, a keycard's verdict, a reset |
| `PowerControlState` | a client to the host; the host to all | the breakers a press flipped; the breakers, the lockout, a lever's click and each slot's last press taken |
| `PowerGridState` | the host to all; a client to the host | every generator's row and each slot's last op taken; a repair, a service, an upgrade install or a hit |
| `FuseTowerState` | the host to all; a client to the host | every tower's row (kind, broken, fuses, puzzle, panel, levers), each slot's last op taken and last claim refused; a press of a puzzle button, a lever or the retract, a fuse pulled or inserted |
| `TurbineState`, `WindowCleanState`, `GrimeState` | each peer or the host; `GrimeState`: a client asks, the host answers and sends | the driver floats; a decrease (a decal's dirt or its end; the host's answer to a cut or refused ask, adopted as is) |
| `DecalBind`, `DecalDrainDone` | the host to a client | a grime decal's element id with its class, place, turn and value, sent to a joiner in a paced drain and live after it; the end of that drain |
| `SpillState`, `SpillIntent` | the host to all; a client to the host | a spill's class, transform, decal turn and dirt; a client's spill from its hand (a wipe is the decal's element ending) |
| `SpillPour`, `SpillPourIntent` | the host to all; a client to the host | where a bottle poured and who poured it; a pour of a bottle in a client's hand |
| `DroneState` | the host to all | the drone's transform and flags, among them its leave timer |
| `DroneFlyIntent` | a client to the host | the face pressed, the keyboard or the leave timer, found by the sender's reach to a console; or the drone's sack taken off, judged by its reach to the drone |
| `WoodchipperState`, `WoodchipperIntent` | the host to all; a client to the host | a chipper's key, its fuel and on/off, and to a joiner every chipper's; a client's pour (the fuel its copy gained) or press (the state it wanted) |

## Late join

Every channel snapshots the full state of every indexed instance to a joiner at its ready edge,
open and closed alike, because the save the joiner loaded, the host's captured at its join, holds
neither a state the game does not save (a server box's `active`, a sink's tap) nor one changed while
the joiner loaded; an oven's repair is in that save, and the snapshot says it again; the keypads, the power masks, the turbine, the windows, the grime and the
drone's pose are sent the same way, and so is every woodchipper's fuel and on/off. Every live spill goes again at the
ready edge, and a joiner keeps one it already has from the save at that place.

The coordinate towers go to a joiner at the same edge, every tower's row. Its own world's load
would have scrambled again any tower that was saved broken; that roll is refused, so the row is the
state it shows, and the first rows a world takes play no sound.

## Known limits

| Limit | Evidence |
|---|---|
| A cord's link is the host's: a client reports the plug its player made and the host's answer settles both copies, so two clients on one cord settle in arrival order and a claim on a cord the host's player is dragging is answered with the host's link. A socket's power, a generator's outlets and a Kerfus's charging are not this lane's. Not yet exercised in a two-peer game run | `[RD]` the cord and socket Blueprint call surface; `[?]` `coop/interactables/cord_sync`, `ue_wrap/devices/cord` |
| A client's spill from its hand lands where its own flight put it, which the host takes as is within 15 m. A bottle's opening click and a liquid that leaves something other than a grime decal are not carried | `[V]` `prop_snack_beer_C`'s `openBottle` plays `impact_plastic_cue`; `coop/world/spill_sync` |
| A client's light-group index has been reported dropping to zero after a join; not reproduced | `[?]` [issue 11](https://github.com/VOTV-MP/Multivoid/issues/11) |
| A woodchipper's chip animation and chip sound are not carried; a client's pour is the fuel its own copy gained, which the host takes up to the room in the tank | `[?]` `coop/interactables/woodchipper_sync`; the cremator's pour into a can is `coop/interactables/cremator_fuel`'s |

## Code map

| Concept | Files |
|---|---|
| the engine and the adapters | `coop/interactables/interactable_channel.h`, `coop/interactables/interactable_sync`, `coop/interactables/door_verb_intent`, `coop/interactables/door_state_verbs`, `coop/interactables/toggle_verbs`, `coop/interactables/verb_lanes`, `ue_wrap/devices/door`, `ue_wrap/devices/door_box`, `ue_wrap/devices/lightswitch`, `ue_wrap/devices/garage`, `ue_wrap/devices/appliance` |
| cords and sockets | `coop/interactables/cord_sync`, `coop/interactables/cord_sync_watch`, `coop/interactables/cord_sync_sockets`, `ue_wrap/devices/cord` |
| security cameras | `coop/interactables/camera_toggle_intent`, `coop/interactables/toggle_verbs`, `coop/interactables/interactable_sync`, `ue_wrap/devices/security_camera` |
| keypads | `coop/interactables/keypad_sync`, `ue_wrap/devices/passwordlock` |
| spilled liquids | `coop/world/spill_sync`, `ue_wrap/actors/grime_spill` |
| power, turbine, windows, grime | `coop/world/power_panel`, `coop/world/power_grid`, `ue_wrap/devices/generator`, `coop/interactables/turbine_sync`, `coop/interactables/window_sync`, `coop/interactables/grime_sync`, `ue_wrap/devices/power_control`, `ue_wrap/devices/windturbine`, `ue_wrap/devices/base_window`, `ue_wrap/devices/grime` |
| the fuse towers | `coop/world/fuse_tower_rows`, `coop/world/fuse_tower_ops`, `coop/world/fuse_tower_kind`, `ue_wrap/devices/coord_tower`, `ue_wrap/devices/radio_tower` |
| the drone | `coop/interactables/drone_sync`, `coop/interactables/drone_call_intent`, `ue_wrap/devices/drone`, `ue_wrap/devices/drone_console` |
| the woodchipper | `coop/interactables/woodchipper_sync`, `coop/interactables/woodchipper_gate`, `ue_wrap/actors/woodchipper` |
| the signal servers | `coop/interactables/server_farm`, `coop/interactables/serverbox_sync`, `coop/interactables/server_upgrade_sync`, `coop/interactables/world_repair`, `ue_wrap/devices/serverbox` |
| identity | `coop/element/portable_identity` |
| tests and probes | `coop/dev/container_selftest`, `coop/dev/door_drill`, `coop/dev/lightswitch_probe`, `coop/dev/drone_probe`, `coop/dev/drone_call_drill`, `coop/dev/light_group_census`, `coop/dev/tower_drill`, `coop/dev/dish_server_drill` |
