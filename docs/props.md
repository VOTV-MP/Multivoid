# Props

## Purpose

Everything a player can pick up, carry, throw, drop, stick to a wall, put in a pocket or take out
of a container: how it is named across peers, where the mod catches its birth and death, who
owns it at rest and in a hand, and what happens to a prop whose own Blueprint keeps changing
it. Trash piles and clumps are a family of their own on [piles.md](piles.md); the item in a
player's hand is on [players.md](players.md); the tools that leave a persistent actor behind, the
grappling hook and rope among them, are on [deployables.md](deployables.md).

## How it works

### Identity

A prop is `Aprop_C` or a subclass, and every keyed prop carries the game's own save key: a
string the prop's construction script mints as a fresh GUID when none is set, and the save
persists. The mod reads it and never overwrites it, with one exception: on a receiver, the
host's key is written into a mirror before its spawn finishes, so both peers hold the same
name. A save-loaded prop has the same key on both peers because both loaded the same bytes.
An element id rides alongside the key on every message (`coop/props/prop_element_tracker`,
`coop/props/prop_synth_key` for the families whose Blueprints mint no key).

### Where a prop is caught

Nothing about a prop is reflected as replication, so the mod watches four seams:

| A prop that | Is caught by |
|---|---|
| came from the save | the shared discovery pass at world start (`coop/element/object_scan_hub`, over the object index the engine's own notifications keep) |
| was born by a spawner (mushrooms, pinecones, forage, a TV spawner's TV) | the prop's initialisation on the host; a client's shared-world spawners are refused (`coop/world/spawn_authority`) and the host mirrors what its own produce (`coop/props/host_spawn_watcher`); a client's forest drop is never born on it, and the host makes it from the client's place (`coop/world/spawner_roll_intent`) |
| was spawned by the spawn menu or extracted from a container on the host | the engine's finish-spawning call, because those births run their initialisation inside the Blueprint and that call is where the actor is finished |
| was destroyed | the engine's destroy call on either role: eaten, broken, picked up into a pocket (`coop/props/prop_lifecycle`); any other end of play (the truck, culling, a lifespan) is told by the host at that end and destroyed by id on every peer (`coop/props/prop_end`); the host's scan is for what is not announced (`coop/props/registry_reaper`) |

A birth message carries the prop's class, key, id, transform and physics flags. For a class that
keeps save state of its own -- a tape reel's progress, a floppy disc's files -- a second message
follows it on the same lane with the prop's whole save record, the bytes the prop's own `getData`
produces, addressed by key (`coop/props/prop_save_data`). Which classes those are is not a list we
keep: it is whether the class declares a `getData` of its own, read from the live class chain, so a
save-backed class the game adds is carried without a change here. A record that arrives for a prop
this peer has not created yet waits under its key until that prop appears, because a key survives
the destroy-and-recreate that made the record need to travel in the first place. A newer record
for the same key replaces the waiting one whether it applies at once or waits too, so an older
record never lands on top of a newer one. A record or a container's contents past one blob (56,092 bytes; a full cardboard box measured 60 to 64 KB, a loaded drone storage 64 to 141 KB) cross as one bulk stream, host to client and client to host, through the lane's own ingest and a per-peer feeder that keeps the newest state last (`coop/props/record_bulk_sink`, `coop/props/record_feeder`, [send-path.md](send-path.md)); a record for a prop destroyed here is dropped, not parked. A record for a prop this player grips waits for the grip to end, and a take ends it: the record is written right before the pocket, the hand or a device's slot takes the prop, or the player carried off a disc without its files; a take the game refuses leaves the prop gripped with the data on it, a wall prop unstuck (`ApplyParkedBeforeTake`, `coop/dev/disc_take_drill`). `[?]` Not run on a rig yet: `coop/dev/bulk_record_drill`.

Drive boxes and reel cases also publish after each native `upd` mutation, including consecutive
changes in one frame. A timed notification window would discard a distinct insertion or lid change
without publishing its final record. Mirrored applications and a joining client's load churn stay
excluded so records do not echo. `[V]` `.github/ci/prop_record_refresh_drill.py` executes the
production callback with isolated engine boundaries; two-peer gameplay remains a separate check.

A canned food (`prop_cannedFood_C` and its variants, a `prop_C` and not of the `prop_food_C` family) keeps `opened`
and `foods` in its record, and the can opener, enough impact damage and eating change them in place, each ending in
`Init`. `Init` also runs for changes that touch neither, so every class's `init` is watched at the script gate, and a
can publishes only when the two differ from what this peer last knew, a can it has not seen comparing with its class's
defaults (`coop/props/prop_can_state`). A record landing here updates what is known and does not go back; a new actor
under a known Key, as a hand's drop makes, is adopted and never published as a change; the host publishes nothing for the host's copy of a client's drop until that client's record lands. `[V]`
`harness/autotest/autotest_can_state.cpp`: two cans, each opened on one peer and eaten from on the other, read the
same `opened`, `foods` and mesh on both peers after every step, with one record per change; the client walks to the
host first, every step waits on the can's state, and the host judges the client's rows (`can-drill: VERDICT`). The
verbs ran by reflection; the can opener's and the use key's own routes into them are `[RD]`.

On the host, a prop born during play -- a device's eject, a drop, a place -- gets its record from
the finish-spawning drain a tick after the birth, because the Blueprint that spawned it fills its
state in after the finish call returns: a disc's eject loads it from the slot's JSON there. The
birth's own initialisation is too early for a record, and without the drain a disc the host
ejected reached every client blank. The drain logs its traffic once a minute
(`HOST BIRTH RECORDS`).

Point-sack redemption is a client intent: the host authorizes reach, destroys its copy, and pays
only once that incarnation has stopped being live (`coop/items/point_sack_intent`). A successful dispatch with the sack still live pays
nothing. A joining client's action is also intercepted: a refused send leaves the sack intact
for another press after joining. `[?]` Concurrent redemption needs a two-peer test; a consumed sack whose payment fails
has no automatic recovery.

### How a birth finds its local actor

A birth names a key, so the receiver looks that key up first and, finding it, converges the actor
it already has rather than making a second one. When the key resolves to nothing there is still a
case to answer: the per-peer natural spawners -- mushrooms, underground garbage -- place the same
logical thing on each peer with a different key and at slightly different spots, and a birth taken
at face value would stand a duplicate beside the copy this peer already grew. So a birth with no
key match falls back to a scan for a prop of the same class, carrying the same `list_props` row,
within 30 cm of where the birth says it is; the first such prop is adopted, re-keyed to the wire
key and bound. With no candidate at all, a fresh mirror is made
(`coop/props/remote_prop_spawn`, `coop/props/prop_fresh_spawn`).

What that scan must never take is an actor that only looks like a world prop. A player's hand
item is one: it is a real actor of the right class, it stands at that player's hands, and it
belongs to the hand lane, which destroys it the moment the hand changes ([players.md](players.md)).
Adopting one binds a wire identity to an actor that is about to disappear for reasons of its own,
and the prop it was meant to name never appears on that peer at all. The hand axis -- this peer's
own hotbar actor and every peer's display mirror -- is excluded from the scan, the same set the
prop census leaves out of its own walk.

### Who authors a prop

At rest, the host. A client never authors the existence of a shared-world prop: its own fresh spawn of a keyed prop is
not broadcast. Instead a client's actions become intents the host performs (`coop/props/prop_drop_intent`):

- **Pick up.** The client's pickup destroys the world actor; that destroy crosses the seam, the
  host destroys its copy, and the key is parked, which records that the host holds no copy now.
- **Place.** The client's fresh spawn is caught at the finish-spawning seam and sent as a drop
  intent naming the parked key, the class and the transform; the host spawns it as the sole
  author and the mirror comes back down the ordinary birth broadcast.
- **Births the client cannot avoid.** A reel ejected from a caddy, a module or a drive taken from
  a rack, an item extracted from a container all materialise on the client first; they go
  through the same door, class-checked at the host, born asleep where the class needs it.
- **Births a player asked for.** The spawn menu, the toolgun, the scrap a hacksaw cuts from a prop with no key (a keyed
  prop's cut is the host's), the crowbar a pry hands back (its begin destroys the held one and its end spawns a new one on the
  prying player's game only), and what the player's own body leaves (its poo effect's poo, a toilet's poo or kidney stone, a
  bucket's poo: `coop/dev/poo_drill`). Not by class -- the menu is the whole catalog, and the world mints those same classes
  per peer, so a class test would double the world. They are admitted on AUTHORSHIP instead: the birth seam asks whether a
  player's own spawn verb is on the stack, which only that instant can tell, from the calling Blueprint frame
  (`coop/props/prop_spawn_authoring`). It crosses as a drop intent and is NOT slept on the host: it must fall there too.

Any other keyed prop a client creates is dropped at that door and never reaches the host: that is
the world's own churn, which every peer produces for itself.

### The data row a prop carries

A prop resolves one row of the game's master table when it initialises -- `list_props`, 2,471 rows,
keyed by the prop's own name -- and copies the whole row into `propData` (all but one path: a prop
spawned with `ingoreFix` set takes only the mesh from the row and keeps its own flags). Four of
its seventeen fields are switches the game itself reads on the interaction path: `heavy` picks lift versus drag,
`canHold` refuses the grab with the same "too heavy" hint a heavy prop gets, `canCollect` keeps the
prop out of the pocket, and `ignoreInteractions` makes the prop no target at all -- the use press
plays the deny sound and returns, and the look-at prompt never appears over it. In the shipped
table 188 rows are heavy, 196 refuse holding, 28 refuse collecting and 8 ignore interactions; a
prop whose name matches no row is holdable and collectable.

This mod reads exactly one of them, `heavy`. That costs nothing wherever the game's own trace
chooses the subject, because the game applies the rest itself; it costs something wherever a lane
picks the subject on its own, which today is the client's pile cone described in
[piles.md](piles.md).

### Holding, throwing, dropping

While a prop is held, its holder owns it. The holder streams the held prop's world transform every
frame, unreliable and newest-wins, under a generation it mints at the grab
(`coop/player/local_streams`). A receiver resolves the prop by key, turns its physics off, and
follows the stream with a snapshot interpolation that shows the copy two pose intervals (35 to 200 ms)
behind on its own clock (`coop/props/remote_prop`, `coop/props/active_drive`). A grab changes
the prop as well as moving it, on the grabbing machine only: the base prop's grab prelude clears its
lifespan, broadcasts that it was touched and wakes and unfreezes it, and a prop carrying the
wall-attach component runs the component's unstick instead. So the first pose of a hold runs the
same prelude on the receiver's copy -- a fire extinguisher on its wall mount, a drive in a slot, a
prop the toolgun froze or a save left asleep, a spawner's prop on a lifespan -- the unstick with the
tool, since the holder had the prop off the wall. The release closes the hold, as do a stick and a
slot that takes the prop from the hand, so a pose still in flight from an ended hold starts nothing:
MTA's sync time context, minted here by the holder rather than assigned. A driven copy the game here
switches back to simulating, as a laptop exit does to a chair another peer carries, is re-latched
kinematic. A copy static here with no unstick is not driven, since the game cannot hold a body that
does not simulate; the refusal is logged once per hold. On release, a reliable message carries the
prop's transform, its frozen and sleep and its linear and angular velocity at that instant -- the
game's throw is not an impulse but the tracking velocity the physics engine accumulated while the
player flicked the camera. The receiver's copy takes the flags and lets go from the holder's
transform, so lost last poses still end where the holder's did, and gets the velocity back unless it
ended frozen in a slot or a mount, where it stays; a stuck wall-attachable keeps the place its stick
gave it. A release for a prop something else moves now -- this peer's own grab, another hold, the
host's driven-prop channel -- changes nothing but its own hold. A release the holder numbered also
makes the receiver call the prop's own thrown event, so the sound and the trail come from the engine.
A stream that stops for half a second, or a holder that switches to another prop, is an implicit release.
Grab and throw sounds the game plays only for the local player are synthesised on the receiver at
the prop's position (`coop/props/prop_sound`), and the pocket blip is relayed
(`coop/items/inventory_pickup_sync`).

A keyed prop or a printed object has one holder at a time (`coop/props/prop_hold_claim`). A grab runs on the grabbing
machine before any message leaves it, so the mod settles a second grab after the fact. A peer whose
copy another hold already drives lets its own player's grab go at once: nothing streams, the deny
click plays and the feed names the holder. Inside one round trip both grabs can still start, so the
host judges every remote hold before its drive starts and keeps the one it saw first: a hold of a prop
the host's player holds, or that another client's hold drives there, is closed and refused to every
client in one `PropHoldRefused`. The refused holder lets go and sends no release, every other peer
drops that hold's drive, and a release of that hold that crossed the refusal moves nothing. A client
that meets a second hold of a prop it already sees held waits for the host's word rather than driving
both. A swinger's drag and a trash clump keep their own rules, and a hook's pull yields to a hand. `[V]`
`coop/dev/director/grab_race_probe`, the same prop on two peers: grabs within 20 ms, the host refused the
client, and no sample had two holders; with the host's grab held back, the client kept the prop and the
host's copy followed it. In those runs the host's late grab did not take the prop, so the local let-go is `[RD]`.

A throw is the game's own `throwShit` on the local pawn: it sets the launch velocity, and every throw
path calls it (`mainPlayer_C`'s hand throw, the grabbed prop's fire press, the host's own). A
script-gate watch on it, filtered to the local pawn by identity, numbers the throw with a sequence that
is never 0 and records it (`coop/props/prop_throw`). The sequence rides the release and the drop intent;
0 means the prop was not thrown, and a fast release with none plays no thrown event. The host then
elects the thrower the prop's syncer, the way MTA's server elects an unoccupied vehicle's: a client's
release from the prop's last holder, or the drop intent of a hand throw once the host's spawn has its
element id, opens a driven row naming the thrower under a new generation and sends the grant unasked
(`PropSyncAnswer`, whose `seq` is the sequence). The thrower's copy has flown since the throw and is
never parked; it streams its pose, velocity and clock on the drive channel, the host's copy follows
the first admitted row, and every other client receives the host's republish. A row's velocity, a release's,
a drop intent's and an End's are clamped to the throw's bounds (`coop/net/throw_bounds.h`; a throw's spin
meets throwShit's ceiling, every other spin a looser body ceiling), and the host relays a client's release
to the other clients itself, after the clamp. The election also needs the release within reach of the
thrower's puppet on the host (the claim's reach); out of reach, the release applies as a plain release.

A thrown prop's rows cost trust, never display. A row whose step does not agree with the speed a prop can
fly is shown like any other (the host's copy and every other client follow it) and counted on the row; a
passing row resets the run. After `kMaxRefusedRows` failures in a row, or twice that many over the flight,
the thrower's right is revoked: the host takes the prop back from the last passing row's pose and velocity
under a new generation (when no row passed, from the release pose at rest), and one line names the slot and
the counts. This diverges from MTA, which bounds nothing on an unoccupied-vehicle
syncer's packet; ours follows the rule that a client's discontinuity costs trust. The host's own grab
throw opens a coast row that streams it to rest. The host's grab, a flight past its bound, a grant that
no row follows, a thrower who leaves, a thrower who falls silent (no admitted row for `kThrowSilenceMs`,
judged per host tick; a claim's row keeps the once-a-second pass and its 5 s) and any end of a thrown prop
nothing was admitted for hand the prop to the host; its copy then continues from the last passing row's pose and velocity (from the release
pose at rest when rows came and none passed; its own state when none came) and every copy follows the host. `[?]` until the throw arms read them.

Joining mid-flight: a peer that becomes world-ready while a thrown prop flies gets the host's copy from
the prop's spawn, the drive's resend of the admitted pose (`OnPeerWorldReady`), and then the relayed
rows of the elected syncer, each carrying the row's generation. A joiner is never the thrower, so it is
never elected. `[?]` until the join arm of the throw drill reads it.

### Dragged by a hook

A prop nobody is holding can still be in motion: a hook's constraint pulls it, a broom pushes it, a body walks into it, it is
born falling, or a hand lets go of it without a throw. The host keeps the set of such props and streams each one's pose
while it moves, and once a second while it stands still under an open row, then one reliable end edge with the final pose (`coop/props/prop_drive_host`). The feeders, the cap, the
rest rule and the receiver's side are on [prop-coasting.md](prop-coasting.md).

A mirror's physics and collision are set to what the game's own initialisation would have
produced on this peer (`coop/props/prop_wire_parity`): it simulates unless static, frozen or
asleep by its flag, and is kinematic while a peer drives it. A spawn or destroy the receiver applied is marked so the symmetric observer
does not broadcast it back (`coop/props/prop_echo_suppress`).

### Frozen and static by the toolgun

The toolgun's prop-properties tool (`tool_propProps_C`) sets a prop's static, frozen and sleep: its `init` is the whole
press, calling the prop's own `setPropProps` with the four values the spawn menu gave the tool, and it then destroys
itself. A client's press is cancelled at the script gate and goes to the host as `PropPropsIntent`: the element it hit,
its camera point, the shot's hit point and the tool's four values. A hit on a keyed prop with no element id is refused
with a notice, as the remover refuses it; an actor the session does not share runs natively. The
host judges the press in the remover's order (`coop/props/prop_tool_flags`): the sender's world and posed body, a live
prop element that is not trash or a kerfur, the right `multivoid.gameplay.toolgun.propprops` (granted by default), a
toolgun in the sender's hand, no other peer holding the prop, and a shot the host's eye could have made
(`coop/props/toolgun_sight`, with the limits it shares with the remover). It runs the game's setter on its own copy, so
a class that overrides it (a landmine, a TV) takes its own path as in single player, and publishes the static, frozen and
sleep it reads back from the actor, with the active value it ran the setter with, as `PropPropsState` to every peer.
The host's own press is published from the tool's
post row. A refused press returns the reason to its sender alone, with the host's current flags when the host had resolved
the prop (a press on an element that is no prop, or before the host is ready, carries none): the client shows the
reason and puts its copy back through `prop_C`'s own setter if it differs.

Every peer that receives `PropPropsState`, the sender included, replays the press on its copy through the same setter
with the host's four values, each state a press, so the collision follows a static flag and an override runs its own
path; an element it does not know is dropped. A joiner's save-loaded copy gets a prop's static from the save and from
the join-window correction (`coop/save/join_window_baseline`), which sends an open container ahead of what is glued in it (the copy carries its
contents), and which now compares static as well as frozen and sleep and sets it through `prop_C`'s own setter, and frozen and sleep also from its snapshot row. A copy this player holds,
or a drive moves, waits for its release before the newest press is replayed on it (an older state parked for the copy is
dropped when a newer one reaches it); the drive's end edge converges static as well as frozen and sleep.

### Sticking to a wall

A prop sticks through its wall-attach component, which the wall-attachable props (the cameras, the
signs) and the plasma TV carry. The component commits its stick inside the Blueprint; the one
visible seam is the commit entry, reached through a latent delay that the engine resumes through the
function dispatch. The sticking peer broadcasts the frozen or static state and the commit pose
before its own hold breaks, on the same ordered lane as the release so the order is structural; the
receiver re-poses the prop and dispatches the component's own force-stick, so the attach, the effect
and the destroy binding are the game's (`coop/props/prop_stick_sync`). The unstick crosses too, since a crowbar's pry frees a pryable sign with nobody holding it: the script gate watches the component's unstick on every route, the unsticking peer broadcasts the prop's pose and velocity, and a receiver runs the same unstick with the tool and lets its copy go. A glowstick's stick, a physics constraint its own save record holds, crosses with that record: the player's stick is published once its constraint is complete, a landing remakes it through the game's own restore (`processKeys`), and a grab frees every peer's copy at the hold's begin (`coop/props/glowstick_sync`).
A crowbar's pry ends in the pried object's own `crowbarOpen`: a wall-attach component's owner (a banister, a sign) frees itself there through the component's unstick, which is this lane's, and a door's pry is the door lane's ([devices.md](devices.md)). The other pryable props change themselves in that body with no component to watch: a plank (`prop_pryablePlank_C` and its edges-only child) clears its static and frozen through its own `setPropProps`, takes the crowbar's kick (its right vector times 150 deg/s) and plays its material's `damaged` cue, and a radiator (`radiator_C`, with the placed `radiator_base1_C` and `radiator_base2_C` below it) and the security TV (`securityTv_C`) run `breakingSequence`: the flags clear, `break()` plays, then a shuffle of the four `PhysicsConstraint`s, and for each in that order a `BreakConstraint`, a random spin of the body and a wait of 1.5 to 3 s. Each peer's shuffle and spin differ, so the copies broke in different orders and rested 13 cm apart `[V]` (rig run, measure arm). The pry has ONE sender, the host (`coop/props/prop_pry_sync`, `prop_pry_host`): the script gate watches `crowbarOpen` by name, and on a client the body is cancelled (the minigame's `end()` still drops the crowbar) and `PryAsk` (278) names the prop and the crowbar's right vector. The host judges it from its queue, a bounded rate for each sender (4, at most 8 waiting): the key names a pryable prop, the sender is within the door lane's reach, its hand held a crowbar last (the prying crowbar destroys the held one, so the hand is empty by now), the key is not pried in the host's record and its copy is still static or frozen (a reload clears the record, not the flags). A refusal is counted and said once per sender per 10 s with no answer, since the asker's copy never moved; a client's kick is only a direction, renormalised, never a magnitude. A grant frees the plank on the host's copy with that kick, or runs a radiator's or TV's own `crowbarOpen` there. Whoever pried (the host's own pry has no ask), the host records the key and sends `PryState` (279), the whole state each time: pried, and which joints its own `BreakConstraint` has broken. A client applies the state, never the verb: `setPropProps`, the plank's sound or the radiator's `break()`, then exactly the masked joints with their sound, and never the shuffle or `SetConstrainedComponents`, so a broken joint is never revived. The freed body is the host's coast (`CoastLetGo`, and `Coast` at each break, since the sequence outlasts one row): every copy parks on the host's first pose and snaps to its rest at the drive's end, so no peer simulates the fall. A second `crowbarOpen` of a pried key is cancelled on either role (a minigame that ends after the host granted another's pry). Late join: a joiner's prop row carries the pry as `physFlags` bit 0x80 and, in the row's spare byte, the joints broken so far (`pryMask`); the joiner records the prop as pried and breaks them silently where the row converges its copy, a save-loaded one or a freshly spawned one, taking only the host's own row. A radiator's save holds all four joints intact, so a joiner that took no row would see it hang `[V]`; a plank's save carries it freed at the host's pose `[V]`, so for a plank the row keeps the record; a copy still static or frozen when its row arrives (its blob was cut before the pry) is freed, silently, and a later `PryState` plays the cue the row left out. What breaks after the row reaches the joiner as `PryState`; one for a key the joiner has no copy of yet is counted and dropped (the row built after it carries the state). Any other `prop_asologoPiece_C` (the basement's secret wall) hangs on the same joints but no crowbar frees it: its `doDamage` does, once its health is spent. A client's copy of a jointed prop takes no damage of its own. `radiator_C` and `securityTv_C` override `doDamage` with an empty body, so only a fixture piece still static takes a swing's damage: a client's judged swing runs `doDamage` on the host's copy of it (`hit_target_prop`, with no election), and its joints cross as above. A swing at a radiator, a security TV or a loose fixture piece elects the swinger like a swing at any other prop (drill `coop/dev/jointed_damage_drill`, reds `jointed_damage_off=1` and `=forced`) `[?]`. A prop with no key cannot be named to the host: its pry is cancelled on a client, said once for each class, and the host's own keyless pry runs as the host's act. `[?]` Nothing here is proven on a rig yet: `coop/dev/pried_drill` (`VOTVCOOP_PRIED_DRILL=host|tv|client|far|twice|join|midjoin`, both peers) judges each arm at its event (the copies rest within 1 cm and 1 degree after the host's last drive End; the joints the engine's `BreakConstraint` broke equal the host's), with a red lever for each mechanism.

A thrown blade's stick is the `velocityStuck_C` component's (the knife, the screwdriver, the dart, the crowbar and the other props that carry it): a hard enough hit along its blade freezes the prop, attaches it to what it struck and plays `stick_cue`, and `awakeUnfreeze` undoes it. Each copy would run its own hit, so the stick has one sender, the host (`coop/props/velocity_stick`): the script gate watches the component's `Hit`, its ubergraph and `prop_C.awakeUnfreeze`. A client's `Hit` runs only on a copy it authors (its own throw) and the commit is asked of the host as `VelocityStickAsk` with the prop's pose and the struck prop's key; the host judges it from a per-sender budget (the sender is alive, drives the prop, which carries the component, and its stick lies within 6 m of the host's copy, which is not frozen already; a hand throw's ask waits for the election at the prop's birth) and answers a refused ask with its own state. The host's stick or unstick goes to every client as `VelocityStick`, and a granted blade hung from a prop is freed by the host when that prop ends, by the host's own destroy or by one applied from a client's word (a pocketing, a judged act); the host keeps what hangs from what, and the stuck blades it replays to a joiner, after its last guest has left, until the session ends (the hangs also end with the world) `[?]`. Late join: at the joiner's world-ready the host sends it every stuck blade with its pose and what it hangs from, without the cue. A row that comes before the joiner's copy of the blade, or of the prop it struck, waits until both have bound; the blade's end, a new world and a disconnect drop it. Drill: `coop/dev/velocity_stick_drill` (`VOTVCOOP_VELOCITY_STICK_DRILL=host|client|forged|join`), the client arm ending with the guest pocketing the struck rock, with a red for each mechanism; not run on this tree `[?]`.

### A nametag

A nametag item (`prop_nametag_C`) carries a tag. Its left click reads the player's interaction hit and, on a prop,
writes the tag into the prop's `nametag`, runs the prop's `setNametag` -- which takes down the floating label it had
and builds one for a tag that is not None -- and destroys the item. A prop's nametag is base save state: a world's
save carries it, but a prop's spawn row carries identity only and its record's base half is the receiver's own, so a
tag reaches another peer only through a save, unless the host sends it (`coop/props/prop_nametag`). The host player's
click runs the game's own, and the watch on its exit tells every client. A client's click is refused there and asked of
the host with the prop's key and the tag; the host applies it when the prop is within the sender's reach and a nametag
is in the sender's hand as the hand lane has applied it (the request waits while that hand state is still owed), within
the sender's budget (two at once, one a second, per occupant of the slot), and tells every client, the sender included,
whose held item then goes as the game's use takes it; the item is the client's own, so it is spent there. A request the
host refuses is answered to its sender alone with the reason, and the item stays. The messages are the `PropNametag`
kind: op 1 the client's request, op 2 the host's tag, op 3 its refusal, a chunked blob on the Default lane, so it
is ordered with the hand state and the spawns. A tag is the first line of a notebook page, which the game does not
bound in length, so a tag crosses at the length an FName holds, 1023 UTF-16 units; the host reads every length from
the message and refuses what does not add up or is not valid UTF-16, with the reason. `[V]` the rig proved this lane's
final bytes (`coop/dev/nametag_drill`: run, host and window green, both reds, `nametag_client_runs` and
`nametag_no_join_replay`, red): a client's tag lands on the host's cup once and its item is spent, the host player's tag
reaches the client's copy, and a tag put on in the join window is on its copy at the join's end.

### Containers

A container's contents are not on the container: every container reads them from one global per-peer array in the
save object, addressed by an index the container holds, and every mutating verb runs inside the Blueprint, below the
two dispatch seams a hook can intercept. The script-body gate does see it -- that is how this lane learns a container
changed -- but it runs on the presser's own machine, and no local body can wait for an answer from across the network. So
the host publishes the contents (`coop/props/container_contents_sync`): one slice of its array per live container is
sent at a joiner's ready edge and on change, and a client's mirror is display only. A client's only slice is a thrown
container's birth, bounded by its arrival rate; the host refuses every other client slice and answers the author with
its own truth (`coop/props/container_truth`). A change a client makes to a shared container is an act the host judges,
and an extraction on a client is a container-extract birth through the intent door above. The game arms a container's
overlap box (the trigger a thrown prop enters to be filed) when a record leaves the container by a player's take,
through the container's own `dingus`; the host's raw record edit never runs it, so the host calls `dingus` once a
client's take is final (`container_act_host`) `[?]`. Whether that box is armed is the host's own physical state: every
slice the host publishes carries it in a flags byte (`coop/props/container_arming`, `container_slice_wire`), a native hook
on `SetCollisionEnabled` marks the container for publication when the box changes (a host take, a broken container, a
roomba's own writes included), and a client's mirror takes its box from the byte and cancels its own `dingus` on a shared
container, so a mirror's trigger is never armed by a client alone `[?]`. A prop a client drives into an armed box is
judged by the host at the host's own overlap, with no client message: the host's copy is kinematic there, so the box's
own body would refuse it, and a PRE on `putObjectIn_overlap` judges it instead (the box is armed, a held or claimed
driver is within reach, no client holds the container, the body's silent gates pass, the prop fits), ends the driver's
row or drive so the copy simulates, and lets the game's body file it. Every such put is filed, refused with its reason, or
dropped and counted. A put that cannot be judged yet waits for the edge it needs: a client's hold ending, the prop's id
binding, or the container changing (the last two for at most 2 s, then it is refused as unread); the host's own put on a
held container waits too. A prop still in the box by then with no driver is pre-checked the same way and the game's body
runs on it, since it fires no second overlap, and the game's own body may still refuse it. A refusal stands while the
same drive does, until the container changes. A client's own copy of the call on a shared mirror is cancelled whoever
calls it (the container's own overlap graph, a drone sack's trigger, a cleaner's own graph, which a client never runs), since the mirror is display only. A joiner needs no replay: the put is one host step, so a joiner seeded
before it receives the prop's destroy and the container's publication, and one seeded after receives the container with
the record `[?]`. The open and closed state is a keyed-device channel like a
door's ([devices.md](devices.md)). The single-slot verbs are reverse-engineered and designed and not built. A guest
putting on a backpack asks the host (`coop/props/pack_handover`), which writes the pack with its contents into the guest's
stored profile and destroys the prop; the guest files it from the profile stream's news `[?]`.

A container that breaks spills its records, then is destroyed. A client's lethal hit on a container it authors is cancelled and sent to the host (`ContainerBreakRequest`), which breaks its own copy when the sender authors it and it is in reach of the sender's body; a sender whose row stands on the prop, since it syncs it, is held to the distance a syncer may stand at (130 m), so a throw that carries it far still breaks it `[?]`. A prop whose break is a blast (a bomb barrel, a gas can, a bomb bottle, a helium balloon, an exploding crystal, an explosive drive) goes the same way, so its blast is the host's and reaches every player, and so does a goose plush, whose break bears a hundred Rufus ([npcs-and-kerfur.md](npcs-and-kerfur.md)). A client's hacksaw cut (`coop/props/hacksaw_cut`, any keyed prop) is asked before it completes: the saw's ReceiveTick is cancelled on the tick that would finish it and on every one after, and the host makes the whole cut on its own prop (`coop/props/saw_cut_host`), named by element id with its key agreeing, when the sender lives and holds a saw, the prop is live and unheld, the game's own saw would start on it (not static or frozen, heavy, a surface it saws, `isNotSawable` false) and its surface is within 200 cm + 100 cm of the puppet's eye: the scrap of the mesh's surface is born on the host, the prop's `broken` runs there, the prop ends on every peer, and the client's saw then ends its cut; a refusal gives the game's own hint and ends it `[?]`. A saw of any peer in a shared world, the host's too, has its tick cancelled once its target is gone, so a second cut spawns nothing; the saw's own timer ends it `[?]`. `[V]` `autotest_container_gaps`.

### A record that changes in place

A prop's save record crosses on every birth path and on no other, so a prop whose record changes
while it sits there tells no one. Two classes do that under a player's hand: the drive box and
the tape reel case. Each has a lid and its contents in the record, taking the lid off spawns it
in the presser's hands, and putting a drive or a reel in destroys the held one and stores it in
the record. The lane watches each class's own `upd()`, which every mutation ends in, and
republishes the record: the host broadcasts it, a client's goes to the host as an intent the
host re-publishes. The far side applies it through the prop's `loadData`, whose `upd()` redraws
the reel case; the drive box's look follows its name, which a record does not carry, so the
receiver re-derives it from `opened` (`coop/props/prop_record_refresh`).

### Notebook

A notebook's pages are `text` on the prop, which its own `getData` and `loadData` save, so the
text is the prop's save record and crosses on the record lane above with no message of its own.
`coop/interactables/notebook_sync` adds what that lane cannot know, the editor.

- **One editor at a time.** The open editor claims the notebook, a claim keyed by the prop
  (`coop/interactables/device_occupancy`); a second peer pressing E on it is denied.
- **What the editor wrote.** The editing peer publishes the notebook's record when it closes the
  editor and, while it holds the claim, at the editor's own commit (focus leaving the box, or the
  game's commit) when `text` differs from the last text published or applied, at most once every
  2 s; a change the gate held back goes with the next commit or the close. Live text crosses at a
  commit and at the close, not per keystroke: the widget writes `text` only then, and the lane reads
  that array, never the box. The host's own edit publishes the canonical the same way.
- **Who the host believes.** The host takes a client's record for a notebook from the slot that
  holds its claim, or from any slot while nobody holds it: a free notebook is anyone's to change,
  which a torn page added to it is. A record from another slot while a peer holds it is refused
  and logged. The rule is judged where the record lands, so a record that parked first (the
  host did not index the notebook yet) is judged by it too, and is republished to the other
  peers only when it lands, never at arrival. It is registered with
  `coop/props/prop_record_gates`; the record lane names no class.
- **The close reaches the host while its sender holds.** A client keeps the claim after it closes
  the editor until the host's
  republish of its last publish comes back (the lane's acknowledgement: the canonical record for
  that notebook's Key arriving after its publish), and lets go anyway after 10 s, logged. Opening
  an editor while that wait is pending ends it: the old claim goes, then the new open is handled.
  A host's own close needs no wait: it is the canonical. A client's close of a sheet in its own hand waits for nothing either: the host's world has no such prop, so the record parks there until the sheet is put down. `[RD]`
- **No echo onto the editor.** A peer that holds the claim and has published the notebook in this
  claim applies no record for it, whether it arrives live or from the park: its own edit is the
  newer state. Before its first publish it has nothing newer to protect, so the previous editor's
  close, which the host sent before the grant and the grant overtook, is applied, and the open
  editor's page is reloaded from the notebook's `text` through the widget's own page load
  (`init`), so the box shows what was applied and the lane measures later edits from it. Text
  typed in the box and not yet committed at that instant is dropped by the reload; the window is
  the round trip after the grant. If the reload does not dispatch, a warning says so once. The record a drop owes a notebook the
  host just spawned lands under any claim, and an editor already open on that notebook is reloaded the same way `[RD]`. The mark, the
  wait and the baseline reset when the claim ends, by whatever route: a release, a lost race, the world going down, the session ending.
- **A page added outside the editor.** Using a torn sheet on a notebook (`playerUsedOn`) appends the
  sheet's text to the notebook's and destroys the sheet, with no editor open and no claim. The
  verb's end publishes the notebook's record when its page count grew, from whichever peer ran it;
  the host's rule takes it while nobody holds the notebook. While another peer has the notebook open
  the verb is cancelled at its start on the peer that ran it, when the hand holds a torn sheet: the
  sheet stays in the player's hand and a notice names the holder, because the game cannot merge two
  writers and the open editor's close would overwrite the page on every peer. Any other use of a
  held notebook runs as the game has it. One window remains: a page added before this peer has heard
  the other peer's claim (about one round trip after that peer opened the editor) stays on this peer
  and is overwritten at that holder's close. The root fix, the host running the page add on behalf of
  the peer that pressed it, is a recorded follow-up and not built.
- **Forced exits.** Ragdoll, a faint and death leave the interface without `quit`, as in the
  single-player game, so the box's uncommitted text is lost there and nothing is published.
- **Late join.** A joiner is handed every prop's record in the snapshot, the notebook's last
  published text included, and the claim table, so it reads the text as last published and is
  denied the editor while another peer holds it; the close then reaches it as an ordinary record.
- **The ceiling.** A record over 56,092 bytes (one blob, less the slot set's head: `coop/props/disc_record_ceiling.h`, the
  disc slot's ceiling too) crosses as a bulk stream instead of chunks, up to 512 KB (256 KB from a client), so a long text is carried whole.

A page torn out of a notebook is `prop_notebook_paper_C`, born by a client's prop birth route
(`coop/props/prop_drop_intent`), as is the `prop_paper_drawable_C` a client's pencil makes of one, whose claim waits for the host's copy and whose save record stays home: its `index` is a place in that player's own list of drawings. The drawn pixels cross as kind 2 of the object-content lane
(`coop/object_content/kinds/paper_drawable.h`): the watch on `ui_paperDraw_C::quit` and the forced exits read its 210 x 128 `rt`, the host
judges and applies it, a read with no stroke sends nothing, a stale copy is refused at the screen's open (the revision gate), not at the grant. `[RD]` for the Blueprints, `[?]` until the paper drill has run.

### Sleeping bags and mattresses

`prop_sleepingbag_C` exposes `actionOptionIndex` and has an `unwrapOnBed` field. Its generated
Blueprint graph carries a `FinishSpawningActor` result typed as `sleepingbagWrap_C`. The wrapped
form derives from `bed_C`, which derives from `Aprop_C`; it exposes `fold()`, whose graph carries a
`FinishSpawningActor` result typed as `prop_sleepingbag_C`. The blue, brown, Stolas and mattress
forms are subclasses of these two base classes. `[RD]`

The deployed Blueprint form finishes with `Key=None`; after `FinishSpawningActor` the host assigns
it a random prop key (the persisted kind) and retries the ordinary lifecycle express. The client gates the
`actionOptionIndex` press of the packed bag (action 4, the unroll) and of the deployed bag (action
7, whose graph calls `fold()`); it watches the press and not `fold()` itself, which the deployed
bag's own `BeginPlay` also runs when its foundation traces fail and which no player pressed. It
sends the source prop's host element id and the action byte, and cancels its local Blueprint
verb once the host was asked; a press the client cannot send (the source has no host prop id, or the
send fails) runs on its own copy as it would with no lane. The host checks that the sender is in
reach, that no other peer holds the prop, and that the named prop is still in the expected form
with the action byte of that form, then invokes that same Blueprint verb on its copy. The Blueprint
owns the replacement birth and source destruction; the host spawn watcher and prop lifecycle carry
those edges to every peer. The joiner's host save and ordinary prop snapshot seed whichever form is
live. The client does not choose the replacement class or transform. `[RD]`
`coop/interactables/sleepingbag_sync`, `ue_wrap/actors/sleepingbag`, `coop/props/host_spawn_watcher`,
`coop/props/prop_lifecycle`. Whether a deployed bag already in the host's world before the session
(loaded from a save) carries a key is not measured; one without a key gets no host prop id and its
press takes the local path above. `[?]`

Unfolding is relayed as the interaction action byte so the Blueprint retains its own placement and
mattress branches. The host runs it with the sender's remote-player puppet, preserving the game's
player-relative checks. The intent is refused if the source lacks a host prop id, is out of reach,
or has already changed form. `[RD]` the packed Blueprint graph uses two sphere traces, checks the
target bed, spawns the wrapped actor and destroys its source; the wrapped graph's `fold()` spawns a
packed actor and destroys its source. `[V]` sleepingbag CFG and generated SDK parameters.

A mattress lying on a bunk bed (`bed_bunkMattress_C`) is taken off by its action 7, which spawns the
packed mattress and destroys the source the same way; that press rides the same intent with the
mattress's host element id and the action byte, and the host accepts only that class and action. The
packed mattress is a `prop_sleepingbag_C` and keys itself like any prop, so the ordinary prop
lifecycle carries it. `[V]` `bed_bunkMattress` and `prop_sleepingbag_mattress` Blueprint decompiles.

### Props that change on their own

A joiner loads the host's save, so every keyed world prop is a real save-loaded actor with its full Blueprint brain ticking on
every peer, and no wire carries arbitrary per-prop scalars. A prop whose brain advances a local accumulator (concrete drying, a
wall curing, food rotting, a plant growing) therefore simulates on each peer independently and drifts; a prop whose change is
derived from the shared clock does not. The rule is that the host owns autonomous progression, in one of three shapes chosen
per prop: park the brain and let the host author the progression through the existing lanes (the pile shape); a host corrector
that re-snaps a deterministic, clamped accrual when the game keeps re-enabling the tick (the tape reel, at one hertz); or an
anchor, a start stamp every peer computes from, valid only while the rate is constant ([architecture.md](architecture.md),
where the authority is going). The reel corrector and the food's tick gate and the buckets' lane are built. The white mushroom
(`prop_food_mushroom7_C`) crosses as any prop; a client clears each copy's looping puffball timer at its BeginPlay
(`coop/props/prop_food_sync`), so only the host's turns. `[V]` on the rig (`harness/autotest/autotest_farm_harvest.cpp`): host
copies armed, the client's not, and the host's turn leaves puffballs on both.

A world food takes the first shape (`coop/props/prop_food_sync`). Its tick rolls temperature and spoilage and, at the
ends of the range, spawns a burnt or frozen copy and destroys itself, so a client's copy is refused its tick at the
script gate (`coop/props/food_tick_gate`: `prop_food_C.ReceiveTick` and the five subclasses that declare their own, a
switch on the actor's tick being undone by the food's `init` and the coffee cup's BeginPlay; the beer's tick, its spill,
has the same row, which the wine, declaring no ReceiveTick under the beer, inherits [V]) and takes the host's
temperature, ripeness and uses, sent when they move, and the two poison fields a bite reads (written only by an MRE's `spawn`, on the content it poisons; every FoodState carries them, so a content's birth, a change and a join all deliver them
and the SP save record, which holds none, is not their carrier). A client's bite runs on its copy, for its own hunger and effects, and goes to the host as `FoodBite`; the host
judges it within 400 uu of the sender's body (the door's and the coffee's reach) and takes at most one bite per 200 ms
from a slot, and its count answers. A bite it refuses changes nothing there and is answered with the food's own
`FoodState` to that slot, once a second at most, which puts the client's count back; the client's hunger and effects
stay its own. A last bite is already the host's through the prop act lane. A joiner gets every food again at its ready
edge, and a value whose copy is not born yet waits for it with no time limit (512 at most; at the cap the oldest is dropped and logged). A copy whose tick is refused paints what the tick would, its steam and its frozen look. A food in a hand is its
holder's: it keeps its tick, its condition goes out as `FoodHand`, and the copy the others show in that hand is refused
its tick on every peer and takes it. A client that lets a food go sends `FoodRelease`, taken from the player's drop bodies (`simulateDrop`,
`forceDrop`), since the host's new copy has none of what the hand kept, and the host takes over `[V]`
(`harness/autotest/autotest_food_state.cpp`: conditions, bites from each peer, a last bite, one burnt food on both, a
burn written on a client's copy, steam and the frozen flag, a held food shown both ways, a throw from each peer, a
rejoin; the verbs by reflection and the food `prop_food_C`). The host judges a release as a bite, within reach, with
its temperature in 0 to 2000, its ripeness finite and in -1 to 1e9, and its use count no higher than the host copy's;
one whose copy is not born yet waits 30 s for it, judged against where the sender stood, and a refused release is
answered like a refused bite. A held food placed down, not thrown, is run by the same drill on both peers `[?]`.

A raw patty or sausage, burger or hotdog dough, a cookie tray and a bread mold bread convert on action 4, and the lantern
prank's notepad on any use: the body makes other props and destroys the one used, so a client's use is asked of the host
(`coop/props/prop_act_request`), which runs the body on its own copy while the client only removes its own
(`coop/props/prop_act_host`). What it makes is the host's birth and the old one's end the host's destroy, so every peer takes
both through the seams, and the notepad's Ariral is the host's NPC, caught at its spawn (`coop/creatures/npc_world_enum`) and
mirrored in the session. A later joiner is sent what was made from the host's live props and never the raw one: the act
drill's `convert` phase has a rejoined client, after its own snapshot, hold a mirror of the first two props of each
conversion, failing when they are left out (`coop/dev/prop_act_drill_convert`). The Ariral's join is the NPC lane's: the last
client leaving drops the host's NPC elements, and the next join registers a standing NPC under a new id.

A world bucket's water, a concrete bucket's concrete and a cement bag's units are the host's, the base's mop bucket among them,
and a client's verbs on them are asked of the host ([props-buckets.md](props-buckets.md)). A placed radio or TV, and the ATV's radio, are the host's too ([radio-and-tv.md](radio-and-tv.md)). The laptop's photographs are one album for every player ([photos.md](photos.md)) `[V]`, and a print a guest makes at the fax `[V]` or with the instant camera `[?]` becomes the host's prop (`coop/props/prop_drop_intent`). A camera's shutter and flash play for every player: a client's photo is told to the host, which plays it and sends it on as EventCue 139 or 140, and every peer plays the shutter and spawns the game's `cameraFlash_C` at the camera (`coop/photo/photo_flash_sync`; a photo is an act with no state, so a joiner is sent none; drill arms `shutter` and `shutter_ask` of `coop/dev/event_cue_drill`, red `photo_flash_ask_off`) `[?]`. While the zero gravity event runs, a client's photo the host accepts is also judged as a photo of the event's ship: the trigger's `photoTaken` runs on the host with that guest's puppet standing for the camera's place and the guest's own aim for its direction (`coop/world/zero_gravity_show`; red `zero_gravity_aim_off`) `[?]`. A light's switch and the hot plate's, with the plate's heat level, are the host's too, and a client's press is asked of the host ([props-switches.md](props-switches.md)). A frame's, a held poster's, a held rug's and a flag's custom picture is the host's too, by its file name, and a client's pick is asked of the host ([props-switches.md](props-switches.md#custom-pictures)). A 3D print and the object it prints are on [props-printer.md](props-printer.md). Opening a loose order box (Alt+E) and unwrapping a burger are the host's too: a client's press is asked of the host (`coop/props/prop_act_opening`), which runs the prop's own graph on its copy, so what it makes is the host's birth and the old prop's end the host's destroy. The save's `burger` advancement counts in the host's save whoever unwraps; the burger that completes it stays, and its opener's own profile takes the achievement. A host's own opening runs as in single player, and a joiner is sent what stands `[?]`. A flare grenade, a comet, a lithium piece, a landmine and a disguised prop (the impostor) end by their own act, and that end is the host's (`coop/props/self_end`): a guest's copy never runs it; the guest tells the host where its flare, comet or lithium touched and the host runs the game's own body on its copy; before an impostor the host does not see ends, the host asks its guests, and it stays while any of them sees it; a host alone plays it as single player, and a joiner is sent nothing `[?]`.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a prop at rest: existence, transform, physics | the host | the birth broadcast; a client's births are intents |
| a held prop | the holder; the host keeps one hold per keyed prop or printed object | a per-frame stream under a generation the grab mints; the release carries the transform, the velocity and the frozen and sleep flags, and closes the generation; a second hold is refused |
| a thrown prop after release | each peer's physics, from the same velocity | no stream in flight |
| a prop a hook drags, and one still sliding after the hook lets go | the host | a per-tick stream while it moves; the end edge hands the velocity back |
| a prop's key | the game, once; the host's copy wins on a mirror | never rewritten on the owner |
| container contents | the host | slices of its object array; an extraction is an intent |
| a prop's nametag | the host | a client's tag is a request by the prop's key; the host applies it and tells every client |
| the break of a container, of a prop that blasts or of a goose plush | the host | a client's lethal hit on one it authors is a request; the host's copy breaks, and spills or blasts |
| a stuck prop, and its unstick; a pried plank, radiator or security TV | the peer that sticks, frees or pries it; every peer runs the component's or the prop's own verb | one reliable message |
| a self-changing prop's progression | the host | park, corrector or anchor, per prop |
| notebook editor occupancy | the host arbitrates | a claim keyed by the owning prop |
| notebook page text | the editing peer; the host takes it from the claim's holder, or from anyone while it is free | the notebook's own save record on the record lane, at the editor's commit and at the close |
| a world bucket's water, a concrete bucket's concrete, a cement bag's units | the host | rows when they change; a client's verb is an asked family; a client's water bucket copy ticks on the host's last row |
| a client's shared-world spawners | the host | refused on a client at the script-body gate; shared-world content arrives only from the host |
| a starving player's food hallucination (`prop_burgerHallucinate_C`) | that player's machine | per-player: never broadcast or snapshot-expressed; before, the host's became a real prop on every client `[V]` (`coop/props/prop_lifecycle`) |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `PropPose` (stream) | the holder to all | the held prop's world transform, per frame, and its hold's generation |
| `PropSpawn`, `PropDestroy`, `PropSelfEnd` | the host to all; a destroy from either role; `PropSelfEnd` between a client and the host | class, key, id, transform, physics flags, the birth scalar; the key and id; an end by the prop's own act: the id, a client's contact and its place, the host's question and a client's answer |
| `PropRelease` | the holder to all | the prop's transform, its inherited linear and angular velocity and its frozen and sleep at the edge, the hold it closes and the throw sequence (0 = not a throw); a client's goes through the host, which clamps it and sends it on |
| `BucketState` | the host to all | the rows of the host's water buckets, concrete buckets and cement bags that changed, numbered per element; every one to a joiner |
| `PropHoldRefused` | the host to every client | a hold the host refused, by its holder's slot and generation, the prop's key, and the slot whose hold keeps the prop |
| `FoodState`, `FoodBite`, `FoodRelease`, `FoodHand` | the host to all; a client to the host; a client to the host; the holder to all | a world food's temperature, ripeness, uses and poison; a client's bite; the condition of a food a client let go; the condition of the food in a hand |
| `PropPropsIntent`, `PropPropsState` | a client to the host; the host to all, or to the sender alone for a refusal | a client's press of the prop-properties tool with the tool's four values; a prop's static, frozen and sleep read back from the host's copy, or the reason the press was refused `[?]` |
| `PropDrivePose` (stream) | the host to all; a syncing client to the host | the poses of the props under a hook's drive or a broom's push that moved since their last one, a still one's again each second, with the claim generation; a client's rows of the prop its own interaction moves, which the host judges before it relays one `[?]` |
| `PropDriveEnd` | the host to all; a syncing client to the host | the final pose and velocity of a driven prop that rested or that a hand took; closes its generation; a client's End is admitted when it is the row's syncer `[?]` |
| `PropSyncClaim`, `PropSyncAnswer` | a client to the host; the host to that client | a client's request to sync a prop its interaction moves, and the host's grant, refusal (with the reason) or revoke (with the generation); the host also grants a thrown prop to its thrower unasked, `seq` being the throw sequence `[?]` |
| `PropDropIntent`, `ReelEjectIntent` | a client to the host | a place, a throw or an unavoidable birth, for the host to author, with the placed root's velocity and the throw sequence |
| `PropNametag` | a client to the host (op 1); the host to all (op 2), or to the requester alone (op 3) | a prop's nametag: the prop's key and the tag; the slot whose item it was; a refusal |
| `PropStickState` | the peer that sticks or frees it, to all | frozen or static, the commit pose and the hold the stick ended; or an unstick, with the pose and velocity |
| `PryAsk` | a client to the host | a client's crowbar pry of a plank, a radiator or a security TV, asked instead of run: the prop's key and the crowbar's right vector (the host renormalises it); never relayed |
| `PryState` | the host to all clients | a pried prop's whole state each time: pried, and which of a radiator's or TV's four joints the host has broken; never relayed; a joiner's prop row carries the same two values |
| `VelocityStickAsk`, `VelocityStick` | a client to the host; the host to all clients | a blade a client drives stuck on its own copy, asked with its key, pose and the struck prop's key; the host's stick (now, or before without the cue) or unstick, a refused ask's answer and a joiner's replay to one slot; never relayed |
| `PropSnapPos` | the host to one joiner | a position correction for a save-authoritative prop moved in the join window, with a keyed prop's frozen and sleep; it carries the host's drive context for the prop (claim generation and open), the client drops one older than a drive END still on its copy, and a prop a hand held after its correction went out gets a follow-up after the release `[?]` |
| `ContainerState`, `ContainerContents`, `ContainerBreakRequest` | the presser; the host; a client to the host (op 1) and the host to the requester (op 2 refusal, op 3 cut made) | open or closed; one slice of the host's object array, its nested containers' contents in its tail; a break or a saw's cut the host makes for a client, or its refusal with a reason |
| `InventoryPickup` | each peer, relayed | the pocket blip, so others hear a pickup |
| `RoombaState`, `RoombaIntent` | the host to all; a client to the host | a robot cleaner's id and whether it runs; a client's press with the state it wants |

## Late join

The join page owns the mechanism: explicit deletes for the props the joiner's save had that are
gone from the host's world, then the snapshot bracket with one spawn per live keyed prop (adopted by
key, created when missing, transform converged), then position corrections for what the host moved
during the window, then the membership sweep that removes the locals the host never claimed. A keyed
prop's frozen and sleep converge with its snapshot row and its correction (static with the correction), and a flag change without
a move gets a correction too, so an extinguisher taken off its mount during the window is loose on
the joiner; a wall-attach component's owner converges its stuck state there through the component's
own unstick or force-stick, so a sign pried in the window is off its wall. A stuck prop otherwise
reaches a joiner through the save, which carries the frozen and static state. A glowstick's stick comes with its record behind its spawn row, a stick whose struck prop is not bound at the joiner waits for it (`coop/props/glowstick_struck`), and a hold of it that began before the join reaches the joiner as the host's freed record. A prop's nametag comes with the save, and a tag put on after the save's cut with the host's connect replay: each prop
whose tag the session published is named to the joiner alone with the tag it carries then, ahead of the snapshot's
props, so a copy the save loaded takes it at once and a prop the snapshot births takes it when it appears: the client
keeps the tag by key until the key index shows the prop, and drops it with its world or session. A prop the host's
index could not answer for is asked again each tick `[?]`.
Container slices are
sent per live container at the ready edge. A joiner gets no held-prop or driven-prop pose until its
world is ready, since the release and the end edge that close them are not sent to a world that is
not ready either: a prop held at the join resolves on the first pose after it, and at the ready edge
the host re-sends every driven prop's pose, the resting ones included, which the delta gate would
otherwise never send. An end edge that reaches a joiner before the prop it names is kept until the
prop resolves.

## Known limits

| Limit | Evidence |
|---|---|
| Two players who grab one keyed prop inside one round trip both hold it until the host's refusal reaches the one it did not keep, so the refused player sees the prop in hand for that round trip before it is taken away. A swinger's drag has no such judge: two peers dragging one lid each move their own copy. A release delayed past another peer's whole later hold of the prop still puts it back where the first holder let go, and a join's snapshot row read before a live stick, unstick or release can reach the joiner after it and undo it there, until the window's late re-flush corrects the prop | `[V]` the grab race (`coop/dev/director/grab_race_probe`): both peers fired the grab within 20 ms of each other, three runs; the host refused the client's hold each time, the client let go with no release, and over a 4 s watch no sample on either peer had two holders and the client's copy followed the host's stream in 138 of 139; `[V]` `coop/props/remote_prop_drive` leaves a door the local player drags to that drag; `[RD]` the rows carry no version; the join gate holds a live stick or release behind the snapshot rows, so a joiner applies the rows first `[?]` |
| A prop let go of without a throw (a drop, a place) is flown by the host and streamed to rest, so the player who let go sees its own copy pulled onto the host's path, and past 32 coasting props a let-go lands by each peer's own physics. Before the host flew it, a fire extinguisher dropped from the hand ended between 0.2 and 152.6 cm apart on the two peers over fourteen drops, the widest where the client's copy stayed on a surface about a metre up that the host's copy landed on and rolled off | `[V]` the fire extinguisher drill (`coop/dev/fireext_drill`): the host's rest line (its last watch line where its copy had not settled) against the client's last watch line, which prints a move of 3 cm or more |
| A prop whose own grab prelude adds to the base one gets only the base one on a receiver: the sprinkler's also detaches its hose; the grabber's own cut reaches the others through the garden hose lane ([deployables.md](deployables.md)), which a grab of the sprinkler has not been driven through on the rig. The glowstick's replaces the base one with its own release, which a receiver runs at a hold's begin (`coop/props/glowstick_sync`) before the base one | `[V]` the sprinkler and glowstick Blueprints: `prop_sprinkler_C`'s prelude calls `prop_C::playerGrabbed_pre` and `hose->detachSprinkler`, `prop_glowstick_C`'s calls `releaseGlowstick` alone; `coop/props/remote_prop` runs the base prelude; `[?]` the sprinkler grab through `coop/world/ground_hose_sync` |
| Only the prop-properties tool's press crosses. The stacker sets flags on the props it stacks and on its parent, a grab that unfreezes a frozen prop and a wall-mount that writes static and frozen directly each change the peer that did it alone | `[?]` `coop/props/prop_tool_flags` catches `tool_propProps_C::init` only; not yet measured in a two-peer run |
| Another peer's hold can carry away the chair this peer sits in at the laptop, which single player never allows: the laptop freezes the seat only on the machine whose player sits | `[V]` the laptop Blueprint: `stabilizeSeat` sets the seat frozen, and the exit's `setPropProps` clears it; `coop/props/remote_prop` unfreezes a held copy at the hold's first pose |
| A nested container's contents travel in container slices and the player's profile only: a prop's own record never carries them, so a container whose own record a prop lane sends still names its slot as before; and several signal photos in one record or slice can pass that path's bound (a photo is 8.7 to 23.3 KB, a bound 32 to 56 KB), which refuses that carrier whole with a log | `[V]` `coop/props/prop_save_data` strips the nested contents, `coop/props/container_contents_io` and `coop/items/player_inventory_sync` attach them; `coop/props/container_contents_publish` refuses a slice past the bound | 
| A keyed prop a client creates outside the intent door (a place after a pickup, the whitelisted births, a container extract, a player's own spawn verb) never reaches the host. It is logged now: the drain names its exit, and `[dev] prop_birth_key_probe` tallies every exit by name | `[V]` `coop/props/prop_drop_intent` drops it at the drain; `coop/dev/prop_birth_key_probe` |
| Two peers changing one canned food inside one round trip each publish a whole record, and the last to reach the host stands, so a bite can be lost; a can's `health` travels only with those records, so impact damage short of opening it stays on each peer | `[RD]` `coop/props/prop_can_state` publishes the record and takes no claim |
| Local-accumulator props other than the tape reel, the world food and the buckets drift between peers | `[V]` `coop/interactables/tape_caddy_sync`, `coop/props/prop_food_sync`, `coop/props/bucket_sync` |
| The drops a tipped or dipped bucket pours (`prop_sponge_bucketpour_C`) are a world birth that each peer's own tick makes: the host's cross, a client's local ones are matched to them and rekeyed | `[?]` `prop_sponge_bucketpour_C` |
| A hot food's ignition is the host's alone, since a client's copy is refused its tick, so a client sees no flame on it | `[RD]` `prop_food_C.ReceiveTick`; `ue_wrap/actors/food` |
| A client's food's frost, impact material and freeze sound are painted but only its frozen flag and steam were read back | `[RD]` `ue_wrap/actors/food`, `coop/props/prop_food_sync` |
| A food subclass's own counter (the shrimp's `shrimps`) and its own tick are not carried, and a heating device's work on a client's copy is local until the host's next value | `[RD]` `coop/props/prop_food_sync` |
| A refused bite or release leaves the client's hunger and effects as its copy ran them; only the use count is put back | `[RD]` `coop/props/prop_food_sync` |
| A prop tied by any hook -- a player's, an anchored one, the level's own -- is under the host's stream on every client for as long as the tie holds; one a client cannot lock (ridden, attached or skinned) is parked there and cannot be grabbed until the hook lets go. A joiner takes one at rest on the host's ready-edge re-send, an unreliable datagram: lost, it leaves that prop untaken there until the row says its pose again, a second later | `[V]` `coop/items/hook_prop_claim` claims every tied prop on the host every pass; `coop/props/prop_drive_host` re-sends at the ready edge; `[?]` `coop/props/prop_drive_stream` locks or parks it (`coop/props/copy_lock`) |
| A wall-attachable whose stick replay finds no surface here is frozen in place without the attach, so when the thing it stuck to is destroyed it stays in the air here while every other copy falls | `[V]` `coop/props/prop_stick_sync`'s fallback writes the flag without the component's attach or its destroy binding; `[RD]` the stick carries no parent |
| A prop the driven-prop channel set coasting can come to rest a few centimetres from the host's copy: the host ends a coasting stream once the prop has stood still for half a second and its body sleeps, and the end edge sets the client's copy to the host's pose and hands it back its physics, so each copy settles on its own; a copy something wakes on a client alone is not corrected. The broom drill measured 0 to 6.4 cm, and 12.1 cm for a prop whose support another prop knocked away on the host | `[V]` `coop/props/prop_drive_host` (`kRestMs`), `coop/props/prop_drive_stream` (the end edge restores simulation per `coop/props/prop_wire_parity`); the broom drill's push and dispense phases |
| A prop that a pushed prop knocks moves on the host only: the driven-prop channel is fed by verbs, and a knock is none. One drill run measured a knocked prop moving 25.1 cm on the host and resting 15.9 cm from the client's copy | `[V]` the broom drill's push phases (`harness/autotest/autotest_broomstroke.cpp`); `coop/items/broom_push` streams only what a stroke itself pushed |
| A prop a client cannot lock under the host's drive -- ridden, attached or with a skinned body -- is parked there and cannot be grabbed while the drag lasts: the park turns the body kinematic and the game's grab needs a simulating one. It is grabbable again after the end edge, which comes once the prop's body sleeps | `[V]` `coop/props/prop_wire_parity` records why a kinematic mirror is ungrabbable; `[?]` `coop/props/prop_drive_stream` and `coop/props/copy_lock` (which copies are locked), `coop/props/prop_drive_host` ends a coast on sleep |
| A pose can arrive milliseconds before the spawn that names its prop; that is a race, not a defect, and a ledger tells the two apart instead of warning per packet | `[V]` `coop/props/unresolved_pose_ledger` |

## Code map

| Concept | Files |
|---|---|
| sleeping bag and mattress replacement | `coop/interactables/sleepingbag_sync`, `ue_wrap/actors/sleepingbag`, `coop/props/host_spawn_watcher`, `coop/props/prop_lifecycle` |
| the birth and death seams | `coop/props/prop_lifecycle`, `coop/props/host_spawn_watcher`, `coop/props/prop_element_tracker`, `coop/props/prop_synth_key`, `coop/props/prop_end`, `coop/props/registry_reaper`, `coop/props/prop_echo_suppress`; an end by the prop's own act: `coop/props/self_end` |
| the receivers | `coop/props/remote_prop` (held), `coop/props/remote_prop_spawn` (birth: adopt, converge, create), `coop/props/prop_fresh_spawn` (the materialiser), `coop/props/prop_wire_parity`, `coop/props/active_drive`, `coop/props/prop_sound` |
| one holder per prop | `coop/props/prop_hold_claim`, `coop/props/prop_hold` (who holds a prop on the host) |
| the prop-properties tool | `coop/props/prop_tool_flags`; the toolgun's sight and limits, shared with the remover: `coop/props/toolgun_sight`, `coop/props/toolgun_limits` |
| a client's intents | `coop/props/prop_drop_intent`; a thrown prop: `coop/props/prop_throw`, `coop/net/throw_bounds` |
| the stick, a thrown blade's stick, and a pry of a prop with no wall-attach component | `coop/props/prop_stick_sync`; `coop/props/velocity_stick`; `coop/props/prop_pry_sync`, `coop/props/prop_pry_host`, `ue_wrap/actors/prop_pry` |
| a prop's nametag | `coop/props/prop_nametag`, `ue_wrap/actors/nametag` |
| a prop under a hook's drive or a broom's push | `coop/props/prop_drive_host` (the host's set and stream), `coop/props/prop_drive_stream` (the receiver), `coop/items/hook_prop_claim` (the hook lane feeding it), `coop/items/hook_constraint` (the tie itself, host-only), `coop/items/broom_push` (the broom's push feeding it) |
| the robot cleaner | `coop/props/roomba_sync`; `harness/autotest/autotest_roomba.cpp` (`roomba_drill`) |
| containers | `coop/props/container_contents_sync`, `coop/items/save_record_wire`, `coop/interactables/interactable_sync`; a break, `coop/props/container_break`; nested contents, `ue_wrap/actors/container_inventory` |
| a world food's condition | `coop/props/prop_food_sync`, `ue_wrap/actors/food` |
| a world bucket, a concrete bucket and a cement bag | `coop/props/bucket_sync`, `bucket_own_water`, `bucket_level_judge`, `bucket_pour`, `bucket_pin`, `bucket_record_gate`, `prop_act_bucket*`, `coop/items/item_contents` (the held bag and bucket counts); `ue_wrap/actors/bucket` |
| a record that changes in place | `coop/props/prop_record_refresh` (the drive box, the reel case), `coop/props/prop_can_state` (the canned food) |
| notebook sync | `coop/interactables/notebook_sync`, `coop/props/prop_save_data`, `ue_wrap/actors/notebook` |
| the pocket blip | `coop/items/inventory_pickup_sync` |
| the join | `coop/props/prop_snapshot`, `coop/props/snapshot_census`, `coop/props/join_membership_sweep`, `coop/props/unresolved_pose_ledger` |
| the spawners a client must not run | `coop/world/spawn_authority` |
| tests | `harness/autotest/autotest_grab.cpp` |
