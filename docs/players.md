# Players

## Purpose

The other players as each peer sees them: the body and its motion, what it holds and toggles,
its name, colour and skin; the state that belongs to one player (vitals, damage, death, sleep,
inventory) and who owns it; the roster, and the host's moderation of it. Chat and voice have
their own page; the props a player carries are on the props page.

## How it works

### The puppet

The remote player follows the parallel class hierarchy: `RemotePlayer`
(`coop/player/remote_player`) owns the network state, the interpolation window and a pointer to
the engine actor it renders through, and the engine actor owns rendering, animation and physics.
That actor is the game's own player class, `mainPlayer_C`, spawned as an unpossessed orphan: no
controller, auto-possession and the AI controller disabled at spawn, the per-screen systems
(post-process, microphone, first-person arms) stripped, the game-mode pointer cleared, and both
the actor tick and the movement-component tick disabled, because a ticking player brain would
run the whole single-player logic and clobber global camera state. The puppet's animation
Blueprint reads its own movement component's velocity and mode, and every tick the mod writes
those fields from the streamed pose, exactly what the possessed pawn does for the local player,
so locomotion and leg IK come from the engine with real floor-trace context. Whether an actor
has a controller is the local-versus-puppet test everywhere in the code
(`coop/player/players_registry`).

### The pose stream

Each peer streams its own pose per tick as an unreliable, newest-wins message: position, yaw,
pitch, the head-to-body yaw delta, speed, a byte of state bits, and health, food and sleep as
fractions (`coop/player/local_streams`). Receivers interpolate in MTA's fixed-window linear form
(`coop/element/lerp_window`): the error is cached once when a packet arrives and applied
linearly over the window, then the target is snapped so float drift cannot accumulate.

Two things the game's first-person pawn never produces are synthesised on the receiver. Turning
in place (`coop/player/puppet_body_yaw`): standing, the body yaw holds and the head leads,
and the body turns only once the camera leads beyond the head's reach; moving, the body
rate-follows the streamed yaw. Footsteps (`coop/player/puppet_footsteps`): the puppet's own tick
is off, so the mod reproduces the game's stride accumulator and dispatches the game's own step
function, which does the ground trace, the per-material cue and the world reactions. The pose's
crouch bit (`kStateBitCrouched`) doubles the stride as the game's own does for a crouch, so a player
crawling a vent steps every 75 cm on every peer; the body itself stays standing, since the game has
no crouched pose for it.
`[?]` (the drill `coop/dev/vent_probe`, row `vent_crawl_drill`: the client counts the host puppet's steps over the
distance a crouched host walks and says `rig: VERDICT vent-crawl`; its red is `crouch_bit_off`. The earlier probe
measured 26 steps in 17 s on the client for a crouched host crawling the vent knocker's duct; the row `step_ground_log`
makes the puppet say whether each step found ground.)

A relayed packet names its sender's occupancy of the slot: the host numbers each occupancy and
stamps the number into everything it relays, and a client refuses an older occupancy's packets and
starts a slot's streams over on a newer one (`coop/net/origin_context`, MTA's sync time context).
So a player who rejoins from a new game process, numbering packets from zero again, is seen at
once, and the late packets of one who left cannot bring their puppet back. A run of sixty refused
pose packets is logged with its reason, and its end (`coop/net/stream_refusals`).

A current pose is always stored and always relayed. Nothing at the receive boundary validates motion,
because the game itself teleports the player from ten measured sites, every one in the client's
own process where the host cannot see the trigger; a validator that refused a discontinuity would
refuse a legitimate game event. A discontinuity costs trust in the movement ledger
(`coop/player/movement_ledger`), never display, and any bound is client-scoped.

### Riding a mover
A pose also names what its player stands on when that is a registered mover (`coop/player/pose_bases`; today the cargo lift's
platform): a base id (FNV-1a 32 of the lift's interactable key) and the offset from the platform, beside the absolute position
every other reader still reads (`PoseSnapshot`, 52 bytes). The sender asks its own engine
(`BasedMovement.MovementBase`, `ue_wrap/actors/character_base`); any other base goes as none. A receiver that resolves the id
attaches the puppet's root to the platform, as a seated body is to its ATV, so the engine carries it, and interpolates the offset
(`remote_player_based`). Before, a puppet placed at the rider's last absolute pose lagged the rising platform and its capsule made
the lift's own block test reverse it (once in each of 2 measured runs). `[?]` The base is a claim, checked with no tolerance tied
to the link: XY gap within 30 cm, absolute Z within the lift's stops (minus 50, plus 250 cm), offset Z 0..250 cm; else the absolute
pose places the puppet, counted. A ragdolled or seated body never rides; a joiner needs no state (the pose is a stream). MTA's
contact entity is the precedent (`CNetAPI.cpp:1117-1168`, `:859-991`): world-axis offsets, so a rotating mover needs its own row.
Drill `coop/dev/basedmove_drill`; red `basedmove_base_off`. `[?]`

### Ragdoll and faint

A state bit says the sender is ragdolled: fainted, knocked out or dropped on purpose, not dead.
The receiver shows the fall in one of two displays (`coop/player/peer_ragdoll`), chosen at the bit's rising edge from the host's setting `world.ragdoll_plush` and kept to the fall's end. Off, the default: the puppet's own mesh is detached and simulates on the game's kerfur physics asset, patched in memory (`coop/player/peer_ragdoll_asset`), pulled toward the sender's streamed pelvis, and placed over it when it lies farther than the warp row (`ragdoll_follow_warp_cm`) from it. A puppet carried by an ATV seat is let go at the rise and seated again at the end. A skin change during a fall needs no second rise: the engine keeps every physics body of the mesh simulating through the swap, and the physics asset is patched in place. The body is a physics-body type that blocks WorldStatic and WorldDynamic and ignores every other channel, pawns included (the plush's own table also blocks custom channels, which held a body above the ground in a field run), so it pushes nobody by contact: the push a player standing in its way feels, on that player's own screen, is the fallen puppet's capsule, which keeps colliding during the fall as it does under the plush display. `[?]`
On: the game's own plushie ragdoll body is spawned at that pelvis, the puppet's meshes are hidden and its pelvis velocity is slaved to the streamed pose; the puppet stays attached as the anchor for the nameplate and the recovery hand-off.
The rise completes on the first ragdoll pose after the edge; none within 2 s leaves the puppet standing, said once. The body's rise is placed by its cause. A joiner's first pose of a puppet already carries the bit: the puppet stands at a placeholder, so its mesh is moved onto the streamed pelvis with its feet just above that pelvis's height. A rise after a standing pose is live: the puppet is where the sender stood and the mesh keeps its height; only a puppet over 150 cm behind is moved, in XY. `[?]`
The receive check scales a pose's velocity down, keeping the pose, when its linear velocity is over 5000 cm/s or its angular velocity is over 3600 deg/s: both are bounds on what a viewer writes into PhysX, not the engine's own ceiling (the game raises that to 7.2 million deg/s).

### What the player holds and toggles

The item in a player's hand is player state, not a world entity: the game destroys and respawns
the held actor on every hotbar switch. The owner polls its own holding actor and broadcasts the
class and name on change, and every peer keeps a display-only mirror, placed each tick at the native hold transform and held as the game holds its item: physics
and collision off, `ignoreSave` on so no world save lists it, attached to the puppet's body (`coop/player/hand_item`, `HoldCopy`), and a container's copy takes no slot in the watcher's save (`container_inventory::SkipInit`; drill `carried_drill=display`). Unattached, a held Erie's mirror spawns a live Erie
and destroys itself; a mirror that does is not built again until the item or the puppet changes `[?]` (drill: `coop/dev/hand_copy_drill`). The flashlight rides the item-activation kind: the receiver toggles
the puppet's own light and plays a positional click (`coop/player/item_activate`,
`coop/player/flashlight_click_sound`). The cone starts inside the head, so a body casting shadows from it cuts its own silhouette out of the beam,
which flickers as the body animates. The game leaves a real player's two body meshes
(`CharacterMesh0`, `mesh_playerVisible`) casting no shadow; a puppet kept the class's casting default
and drew that silhouette on every other peer's screen, so its spawn switches both off
(`ue_wrap/actors/puppet_spawn`) `[V]` (`harness/autotest/autotest_beam_look.cpp`: the flags of both
bodies logged side by side, and the host's captures of a client's beam on the floor, the silhouette
there before and gone after). An empty battery switches the light off in the game's `ReceiveTick` with no
function call to observe, so each tick the sender compares the game's flashlight bool with what it last
sent, and the other peer's puppet goes dark too `[V]` (`harness/autotest/autotest_flash_battery.cpp`,
each peer's battery drained in turn).
A carried trash clump is driven to the puppet's hand on
the host each tick (`coop/player/puppet_carry_drive`); a held physics prop is on the props lane.

The mirror is spawned from the class alone, so it showed the class's defaults: a held can opened and eaten
from was full and shut to the others. The hand's owner reads its hand item's record through the item's own
`getData` when its hold changes (the game's `updateHold`, watched at the script gate) or a held can's `init`
runs, and sends it chunked (`HandRecord`) once its hand lane has announced the item, the hold transform left
out: a client's to the host, which parks it as bytes (the newest per sender, within a 4 KB lane ceiling, a record
that arrives while the hand state it follows is owed waits for it), decodes it once the sender's pacing token is
taken, and refuses it, counted per reason and never stored or relayed, when it is keyless, not finite, past the
lane's field bounds, or of a class the sender's applied hand does not hold (a class the sender held a moment ago
is an honest race and dropped silently). Every class its `classes[]` names must resolve to a class in the host's
class index: one the index has not drained yet waits under the index's window, one that resolves to none is
refused (an order box's record names its items' classes, so no blanket refusal of `classes[]` stands: the five
drill arms hold a can, whose record names none) `[?]`. The host stores its own copy and sends that on to every
other world-ready peer, the host's to everyone, every hand's to a joiner (a send the joiner's link refused is owed
to it); the host clears a
record when the hand empties or changes class and sends an empty one, so the next item is not shown it. Each peer
writes it into its mirror through the item's own `loadData`, the leaf state only (a client waits for a class the
record names to load, inside the per-tick budget), and again when the mirror is made anew (`coop/player/hand_record_sync`) `[?]` (a state changed in the hand of another class, an
extinguisher's charge, is not announced and shows the record of the hold). A prop's own `loadData` turns its physics back on,
which also detaches it, so each write leaves the mirror held again (`hand_item::HoldCopy`, the one the mirror's spawn uses too) `[?]`.
The two-peer drill is `coop/dev/hand_record_drill`
(`hand_record_drill=can|hand|joiner|forge|hostile|keyless|oversize|bounds|nonfinite|box|display`, the host's one verdict, four
red arms: `display`'s is `hand_display_redo_off`).

A fire extinguisher (`prop_fireExt_C`) sprays from the hand: its `fire`, the hand's LMB press and
release, turns its spray effect and sound on, and its tick aims the spray along that machine's camera,
drains the charge and casts the game's `extinguishRay`, which puts out what it touches. Hit hard or
burnt in the world, its `shoot` sends it thrusting with its own foam and rays until the charge is
gone. Each ran on the one machine, so the other players saw no foam. Every peer now shows it: a
player's spray goes to the host (`FireExtIntent`), which spends one of the sender's spray tokens,
checks the sender's hand holds an extinguisher, shows the spray on its mirror of that hand and tells
every peer (`FireExtState`), each showing it on its mirror of that hand. Every peer casts the game's
extinguishing ray from its mirror of the sprayer's hand, from the puppet's synced eye along its
synced aim, each frame the spray is on, and the sprayer's own tick casts its own, so the fire in a
peer's own world goes out when that peer's ray reaches it. Each peer rolls its own scatter and aims
along the puppet's interpolated aim, a frame or more behind the sprayer's camera, so a fire at the
edge of the reach can go out on one machine and burn on another. That is transitional: fire runs on
every peer separately until fire itself is synced, and a peer's own ray is the only way its fire goes
out; once fire is the host's, the host's ray becomes the only one. A hand's let-go and this player's own hold change end the spray
as events, and the host's count of a client's charge starts afresh with each new hold.
The runaway thrust is the host's: a client's copy never runs its `shoot` (a client's own held
extinguisher is refused too, and its damage reaches nobody), and a client's damage to a world copy
asks the host (`FireExtIntent` op 3), which judges the sender's ask budget, its reach and the copy
and runs the game's own verb on its copy. The host says each thrust and its charge to every peer
(`FireExtState` op 0), when it begins, twice a second while it runs and when it ends, and a client's
copy shows the thrust's foam and sound (`coop/props/fireext_sync`, `coop/props/fireext_thrust_sync`)
`[V]` (`coop/dev/fireext_drill`'s spray, spray_join and runaway arms each PASS on the rig and each
red arm FAILs). A joiner is told, at its ready edge, every spray under way (the host's own, read off
its hand, and each client's) and every extinguisher that thrusts or has lost charge; a client's ask in
flight is a one-shot and is not replayed. A thrust is shown, not re-cast: a client's copy casts none
of the thrust's rays, and a thrust of an extinguisher in the host's own hand is shown to nobody, until
fire itself is synced and a held prop's thrust has a lane. The charge in a client's hand is the host's count: the spray's
start and end carry the hand's charge, the host drains its own count at the game's rate while it runs,
never above the hand's word, and sends it twice a second and at the end, so the hand, every mirror of
it and a drop carry it `[V]` (`VOTVCOOP_ITEM_TRIP_ITEM=ext` of the item trip probe: six seconds' spray
read 0.900 in the hand, on the host and on both copies after the drop, either player spraying).

### Name, colour and nameplate

The host is the canonical namer. Two clients typing the same name each believe they are unique,
so the one peer that sees every name assigns the display name (a duplicate becomes the name with
a number) and every peer, the named one included, adopts what it is handed
(`coop/player/nickname_arbiter`). Arbitration keys on the roster's occupied rows, so a
reconnecting peer is never renamed for colliding with its own not-yet-reaped ghost.

A name may be written in any script. One place owns the encoding (`coop/text/utf8_codec`), and
two different caps are stated separately: the display policy counts codepoints, the wire and the
buffers count bytes at four times that, so a name that satisfies the policy fits whatever script
it is written in. A single byte cap would give ASCII twenty characters, Cyrillic ten and CJK six.
Bytes arriving from another peer are decoded strictly and a malformed field is refused whole
rather than repaired, because a repair invents a name nobody chose.

Uniqueness is decided on what the name LOOKS like, not on its bytes. Names are drawn by the
game's fonts, and a letter no face has comes out as one box, so two names sharing no character at
all can appear identical; the arbiter folds every character the game's fonts do not draw to a
single sentinel before comparing, so those names collide and one of them takes the number. The set
of drawn characters is baked at build time (`coop/text/drawn_set`), never read from the local
machine, so every host answers the same whichever Windows fonts it has. A name is stored composed
(NFC), so a letter typed with a loose accent is the same name as the letter typed whole. `[?]`

The nameplate is a widget of the game's own UI at the projected head, faded with distance (`coop/player/nameplate`,
`ui/nameplate_widget`), drawn in the viewer's own style: four presets, Custom rows, or Off for no plate at all
(`coop/player/plate_style`, `ui/nameplate_compose`), a machine setting that changes only what this viewer draws, with
nothing sent `[?]`. A per-player preference hides your own plate from others; the host can deny one player that
(`multivoid.plate.hide`, granted by default), and that plate then shows `[?]`. A nickname colour is a per-player preference every
surface (plate, chat, the Players page) reads from one store (`coop/player/nick_color`). The Players page renders a game-thread snapshot of the roster (`coop/player/roster`, `ui/pause_players/pause_players_model`).

### Skins

Every player carries a body-skin name, kept in the ini, announced in the Join and on change, and
applied through one path to both body slots of a pawn (`coop/player/client_model`). A skin is a
cooked skeletal mesh on the game's own anthro skeleton, so the animation Blueprint drives any
skin unchanged; only the mesh and one texture parameter swap. Three sources
(`coop/player/skin_registry`): the stock body; the game's own kerfur-robot bodies, loaded by
asset path, with the variant's effect rig rebuilt on the player body, the face screen, the glow
and the particles (`coop/player/skin_effects`); and converter paks under the game's mod pak
folder, where a single-skin pak's file stem is the skin's name. The starter bundle carries four
scientists, and a new identity rolls one of them at random. The local first-person body wears the
same skin as the puppet and is re-applied across pawn generations (`coop/player/local_body`).
A peer without a pak sees the stock body, by design; nothing is downloaded from another peer.
The Settings > Multiplayer: Profile section lists the skins with a picture of each, shot from a live mannequin
(`coop/player/skin_preview`, `ui/skin_thumbs`). Making a skin from a GoldSrc model, without the editor, is
a converter that needs no editor; the starter bundle is `assets/paks/README.md`.

### Vitals, damage and death

Vitals are per peer: each machine computes its own health, food and sleep and streams them as
fractions for the nameplate's health, hunger and sleep. Damage is victim-authoritative, MTA's shape. A physical
impact (a vehicle, a thrown prop, a coin) dispatches the game's impact events on the body that
was hit, and the game's health is a per-machine singleton, so an impact resolving against a
puppet in the host's world would drain the host; an interceptor cancels the three impact entries
on any body that is not the local possessed player, and the victim's own machine computes the
same contact natively (`coop/player/player_damage`). The damage verb itself is refused on a
peer's puppet the same way: fire and the other status effects tick it from the burning body's own
graph, and a puppet set alight by a fire only this machine shows burned on and shook this
machine's camera once a second. The body's own ignite is refused on a puppet too, the one way a
fire sets a player alight: its burn loop turns this machine's view and plays its pain sound every
second, and only its own tick, which a puppet does not run, would put it out. The host's fire and a
burning wisp reaching the puppet send the owner the ignite (`CrematorHit`); a fire only another client
shows burns nobody, until fire is host-authored. A burning owner's flame is shown: its time rides the pose
stream as a display bit, and the puppet switches the body's own flame on and off, nothing else. A
peer that joins sees it from the next pose, since the bit is level, not an edge.

The hit verbs (`addDamage`, `punch`, `ragdollMode`) are refused on a puppet the same way, whoever calls them.
Creature hits are the one relay: the host runs the creatures. A creature of a parked family (the zombies, the
fossil hound) hits through those verbs, and its copy on a client makes no hit of its own, so when the host's
creature hits a peer's puppet the host sends that peer a reliable `PlayerHit`, which runs the same verb on the
peer's own player (`coop/player/player_hit`), armour and inventory mitigation included, so its health stream
and hurt flash follow. `[RD]`: read from the code, not yet run on the rig.

Death is per peer and runs natively to its end: the sound, the dead flag, the black screen. The
cut is the last stage, the travel that would unload the world.

The game ends a run by travelling to the menu level, and dying is only one of the ways it gets
there: a handful of blueprints -- the game-over actor the Evil and the bad sun spawn, the flesh
NPC's catch, the birch, the skeleton, the tutorial spikes -- travel to the same place without
ever setting the dead flag. Every one of them, dying included, asks for that travel through one
function, and it carries the blueprint that asked as an argument. The mod watches that function
at the script-body gate and reads the author: the pause menu's own quit is allowed through,
because the player asked to leave, and anything else in a live co-op session is refused
(`coop/player/run_end_travel`). A peer's puppet is a player body too and its own graph runs on
this machine, so a false death of the copy reaches the same travel: that one is refused whatever
the revive can do, and this machine's player is not revived for it; only the black screen the
copy's chain put up is cleared.

The pause menu's own quit needs no event running: its Main Menu and Exit buttons ask the game
whether an event runs and do nothing when one does, and Save is greyed out. In single player an
event ends in minutes. In a session the Main Menu button is how a player leaves, and a client's
count holds the host world's events (a creature's, a story event's) beside its own, so a client
could not leave until all of them ended. A video camera recording counts as an event too, and a
dropped camera keeps recording ([ui.md](ui.md), the camera's hint). In a running session the
question those two buttons ask is answered "no event" at the script-body gate, so they act; Save,
the blur and the pause keep the game's answer, and solo nothing changes
(`coop/player/leave_in_event`). `[V]` for a client's Main Menu press during a recording (a
two-peer run: the press reached the travel and the session ended). The rig drill presses it during
an event the drill starts itself (`pause_quit_drill` with `pause_quit_event`, `rig: VERDICT
pause-quit`; its red `leave_in_event_red` switches the answer off and must FAIL) `[?]` until run.

A refused run-ending is answered with a revive in its place: a floor point beside the base's bed (the base gate when no bed or NavMesh point is found, which is open sky `[?]`),
health, the dead flag, the ragdoll, the pause an ending set, and the screen artifacts the travel
used to dispose of -- the damage quadrants, the red overlay and the blood-loss effect
(`coop/player/death_revive`). A host that dies is revived the same way, so a host death does not
end the session; a revive that fails returns to the menu, and on a host that ends the lobby.
Other peers see the death through the ragdoll bit.

### Sleep

The host sleeps with the game's own sleep: its world runs at the game's speed-up and a client sees the
clock and the host's actors move faster (`coop/player/sleep_sync`). A client that sleeps keeps its
world at the normal rate: a watch on the game's sleep call takes the world's dilation back to 1 in
the frame of the call and, while the rest lasts, runs the player's body and the world's effects at
the game's own factor, with food and coffee settled to the rate they would have had
(`coop/player/sleep_rest`). What crosses the wire is who rests. Each peer's state (awake, resting
in a bed or fainted, dreaming in a nightmare) with the bed's class name goes from a client to the
host, which relays it to every other client; the host's own sleeping flag goes to the clients, which show
one chat line naming the host when it rises. A joiner is sent the host's flag and every peer's
state that is not awake, and a leaver is told to every client as awake.

The host chooses whose sleep speeds the world up with the world setting `world.sleep_speedup` ("Time
speeds up while sleeping", shown in the host's world settings and sent to every client), three modes.
`host`: only the host's sleep does, as in single player. `everyone` (the default): the world speeds up
only while every connected player is asleep; a host that sleeps while a player is awake rests as a
client does, its world held at 1, its body and the world's effects at the game's factor, its food and
coffee settled (`coop/player/sleep_rest`), the world takes the game's factor once every connected
player rests or dreams, and goes back to 1 when one wakes. A player who joins is awake, so the world
drops to 1 at its join. `never`: no one's sleep speeds the world up, and the host's sleep rests at 1
like a client's. The clients' line names the mode, and is said again if the host changes the mode mid-sleep. The host's sleep follows a change of the mode, and the last client leaving, at once. `[?]` Not yet run on the rig for the three modes
(`coop/dev/sleep_speedup_drill` has one arm for each, one for the mode changing mid-sleep, one for a client leaving, and a red that makes the host ignore the setting).
The host's own nightmare roll is the game's, 500 s of world time, so while the host rests at 1 it
comes 500 real seconds into the sleep.

A nightmare is one player's. The game rolls once per sleep, 500 s of world time after the sleeper
falls asleep, and the host's sleep runs the world at 20, so a host rolls 25 real seconds into a
rest. A client's rest keeps its world at 1, so the same wait would end after 500 real seconds. The
timing is the one piece the mod owns: it rolls once, 25 real seconds (500 over the same factor 20)
into a rest the client's sleep watch announces, and the rest ends on the game's own wake, which a
second watch announces. The chance is the game's: the bed's own, 0.15 with no bed, none when the
save turns nightmares off. The game's own roll stays held at zero on a client, so it never rolls a
second time 500 real seconds into a long rest. A win
runs the game's own wake and dream, on that player's machine alone: only that player is woken and
teleported into the dream, and every other player sleeps on. A dream is spawned far outside the
map, so on every other machine the dreamer's copy is hidden while its rest state says it dreams:
the hide is taken from the sleep lane's announcement of a state change and from the puppet's
spawn, so a copy born after the dream began is hidden at once (`coop/player/nightmare_roll`). The
dream's own spawns are a mannequin (`dream_mann`) and boulders (`dream_boulders`), neither a prop
nor a lane actor, so no lane carries them to another peer: they stay on the dreamer's machine
(read from the dream scripts, `[?]`). Any running event ends a dream, the game's own rule, and a
client counts the host world's events too. `[?]` until the nightmare drill (`nightmare_drill`,
one run, two reds) has run on the rig.

### Another map: the backrooms

A player's tick traces from last frame's camera to this one, and a hit on static geometry -- a clip
through a wall or the floor -- saves the game and travels to the backrooms (`sl_backroomsObsolete`),
or by a roll to one of two secret maps (`untitled_untitled`, `untitled_219`). The game sends no
player who is sitting, ragdolled, noclipping, asleep or dreaming. A session holds one world, and that travel
took the player out of it, or every player with the host. In a session the travel is refused and the
map is loaded into the running world instead, far below it, on the clipping player's machine alone
(`coop/player/level_visit`, `ue_wrap/world/level_instance`): the player goes in, everyone else
stays in the world, and every other machine hides the player's copy by its pose: each pose a peer
sends carries its position, so a pose below the visit floor (`level_visit::kVisitFloorZ`) is a
player in a visited map, read on every pose, and the copy is shown again by the first pose back
above it. A trip is this machine's own player's alone: a peer's copy cannot author one (the
game's clip tick trips only for the player the local view follows, and a copy's actor tick is
off), but the visited map's placed player can, so a clip check or a loadLevel from any other
player is refused, as is a second loadLevel while a visit is under way.

A player who joins while another is in one of the maps needs no snapshot of it: the first pose
the joiner applies for that player is below the floor, so its copy is hidden from that pose, and a
copy born or respawned below, or a lost pose, is set right by the next one. MTA keeps a player's
interior and dimension as a reliable state with a join snapshot; here the map is a place in the
same world, so the position the pose already carries is the state `[?]`. What the host's save
capture holds while the host itself is in a map (its player below the world, its game instance
flags changed for the visit) is not measured `[?]`.

None of the three maps has a way out. Each ends the game itself: the backrooms after ten minutes,
the secret maps on their own timers and triggers (`untitled_219` after ten minutes as well and at
once if it finds a spectator, `untitled_untitled` after forty minutes and at once if it finds a
grappling hook). That end is refused and answered as a death: the player is revived in the world as
after any death, carrying what it carried, and what it holds from down there with it. A real death
inside ends the visit the same way, and the item that death drops in the map is put back in the
player's hand once it is revived. At the end the map is unloaded and what its script changed for
the whole game is put back: the save slot's name, the game mode, the event it raised, the reverb.

A map loaded into the running world brings what a world of its own has, and the visit answers each
of it. The map's placed player takes the machine's controller as its level begins play: the
controller goes back to the visitor, and the placed player and the black screen it puts up are
removed. The world's sky reaches that far down without bound: its height fog covered the map in its
colour, and its sun, sky light and post process lit a maze the game leaves dark but for the
lantern. The visit hides what of it is shown on the visitor's machine and holds every part of it against the
day-night cycle's own writes (a pre hook on `SetVisibility`, armed only during the visit): a write the cycle makes
on a held part is refused and its value kept, and at the visit's end each part takes the value the cycle last asked
for, or the one it had before the visit. So the sun the cycle keeps off at night stays off, a moon light it turns on
at dusk does not light the maze, and the world comes back as the cycle would have it (Ghezra/Multivoid#39) `[?]`
(a daytime visit hid 6 of the 8 suns and sky lights, the 2 the cycle had off staying off; the new hold is not yet
run on the rig). The level-visit drill reads each held part back once the visitor is home and says `level-visit: ARM
sky`; its red is `visit_sky_all` `[?]`. The visitor's own clip check sees the view jump into the map and back
out: the game's check (`mainGamemode_C::canBackrooms`, which the player's tick asks before every
clip) is answered no for the visit and five seconds after it, and a trip asked while seated or
driving is refused, as the game's own check refuses it. What a map's script
spawns lands in the world's own level, far below it: it stays out of the prop lanes and is removed
with the map. `untitled_untitled`'s hook check counts a hook in the map only, not the world's own.
Its ATV and `untitled_219`'s day-night cycle, copies of the world's own, are removed or held.

The host can close the backrooms for everyone: "Allow the backrooms" (`world.backrooms`, on by
default) in the game's Settings under "Multiplayer: Co-op rules", or `/set world.backrooms 0`. Off, every peer
answers the game's own clip check no for its own player, so no clip is taken and no trip is
sent (the game rewrites `backroomsEnabled` itself, so the mod answers the check, which is the one
place that reads it, and writes nothing into the game's state); a clip already past the check
when the host closes is refused at its loadLevel; a player already in one stays until the visit ends. Turned back on, the game's own logic answers the check again.

`[?]` on the rig, pending this change's own run folder: each map visited by a client and by the
host, the game's own clip on both roles, each end (the map's end, its quit, a real death) and the
backrooms' real ten-minute end; the visitor's controller held its player and its view was in the
map and then back with it, the other player saw the copy hidden by its pose and shown again, and
the visitor came back with its hand item every time. The drill is `level_visit_drill`
(`client`, `host`, `close`, `join`, `alone`).

### Inventory

Per player and private: the contents never cross the wire as gameplay. The host stores each
peer's inventory per save under the identity the peer proved at admission and hands it back at
the next join, before the world exists (`coop/items/player_inventory_sync`). The hand-back is a
substitution, not an addition: a joiner's world is built from a capture of the host's save
object, and that object is where the game keeps what a player carries (`GObjStack[0]`), wears
and holds, so whatever is not replaced there is the host's. A first join gets the three
starter items as copies under fresh keys, because the game's key index holds one object per
key and a copy under its source's key aliases the original the moment either is dropped. What a player wears is a fixed row of slots the hand-back
fills to the save object's count, and the game equips only into a slot that is byte-for-byte its own empty one (a
default record, with an identity transform), so every blank the hand-back writes is that empty, read from the save
object's own `equipment_def` and `hold_def` (the defaults the game's reset copies back), never typed: a blank written with a
zeroed transform was never free, and a joiner could wear only as many new items as slots it had emptied itself. A
profile that stored such blanks is healed at its next join (`ue_wrap/actors/inventory`). `[?]` on the rig (`coop/dev/equip_drill`): measured on the first version of the fix, which typed
the identity transform, every empty slot of a fresh joiner and of a returning one took an item, as the host's do, and without the empty blank none of the client's five did; the version that reads the game's own blank is not yet re-proved.
A bag worn, pocketed or held travels as what it holds, not as its slot number, up to 512 records a bag, three deep and 4096 in all; a profile an older build stored is converted once at the join, copying the bags nobody else names while it fits in 4 MiB,
and the guest is told how many came back empty: the old profile is then kept beside the new as `<guid>.v3.json`, a later, different one as `<guid>.v3-<hash>.json`, never over a kept one `[?]` (`coop/dev/carried_drill`). The
same profile carries the player's vitals (health, food, sleep, the flashlight charge, the food
tolerances and the buffs), which the game keeps in place on that same save object, and where
the player stood: a first join starts from the game's own defaults at the start point (the KPP gate in a fresh game, day 0 to 2; beside the
base's bed from day 3), a
returning player gets their numbers back and appears at the last spot they were standing on
(on the ground, not ragdolled, not seated: a position read while driving the ATV is not a place
a body can be put back), and one who left dead starts a fresh life. The vitals and the position ride a change of the items at once and otherwise go every
30 seconds, or for a large profile every second per 16 KiB of it `[?]`. The host holds the newest profile of every player in memory for as long as the hosted
world lives, so a rejoin gets back what the player left with, and writes the profiles to disk
only with its own world save (`coop/player/player_profile_store`): a pocketed item has left the
world and entered the profile, so a stored profile newer than the saved world would hold that
item twice after a host restart, and an older one would lose it. A host that quits without
saving takes its players' profiles back to its last save together with its world. A stored profile that does not read is renamed to `<name>.unread-<time>`, its player starts again with the starter kit, and the host is told. One whose files cannot be renamed keeps them, nothing of that player is saved for the rest of the hosted world, and the host is told that instead. The copy that
is written is the one taken when the game gathered the world into its save object, which during
a game event is not the moment of the save (see [join.md](join.md), the save transfer). The
profiles are keyed by the file the world is in, under `multivoid\coop_players\<save>\` in the game's `SaveGames`; one world is written under more than one name (a
quicksave writes a new subsave file, a plain save after loading one writes the main slot), so a save to another slot first copies the whole set beside that file. A New
game under an old name clears its profiles (and sets them aside instead while another game hosts that name). A profile reaches the host up to a second after its pickup, so a save inside that second holds one a pickup behind. Every
start moves what an earlier build left in `Mods\Multivoid\coop_players` there, for each save that exists (the rest stays); one that cannot be moved is used where it is
and tried again; across drives the source waits as `<save>.moved` for a later start. Where both places hold a set the new one is used and the old one is set aside as `<save>.kept-<time>`, as is what the mod's folder holds under a name a save is newly written to.
A kept folder lies in `SaveGames\multivoid\coop_players` (one that could not be put there stays in `Mods\Multivoid\coop_players`, which the next mod update empties): to use it, close the game, rename the save's folder there to `<save>.old` and the kept one to `<save>`.
Two games cannot start hosting the same save; a save written under another save's name while that one is hosted elsewhere replaces it, as in the game itself. The identity a set is filed under (`coop/player_data` for the sets) is a key in the game's `SaveGames\multivoid`, sealed to the
Windows install: a sent folder is useless on another PC (a running program is not stopped), and one account is one player, two installs included, the first started
bringing its key `[?]` (`coop/net/peer_identity`; [install.md](install.md#your-player-key)). The world-side effect of a pickup or a drop is on the props lane.

With the host's rule `net.hunger_shared` (Slower hunger in larger groups; off by default) each player's hunger runs at
players^-0.44 of the game's rate, 74% for two and 54% for four, written on each peer's own player through the game's own
hunger multiplier, `mainPlayer_C::foodDraining` (`coop/player/hunger_share`); stamina and sleep are untouched `[V]` on
0.9.0n (a rig run): with the rule on, host and client each logged 74% for two players; with it off, 100%.

### Roster and moderation

The roster is read and acted on from the pause menu's Players page (`ui/pause_players/`, described in ui.md). The same page's World rules button shows every player the rules the world is played under `[V]`. The host's page also has the tabs Seen before and Banned `[?]`.
Slots are recycled, so who is in a slot is a token, never a boolean (`coop/player/roster_ledger`).
A row carries a session-unique player number, zero when the slot is empty, the host's number for
the occupancy that its relay stamps, and everything true of the person while they are there:
nickname, skin, colour, and how they are connected, which the
host measures from the connection and publishes so every board shows the same value. A departure
is a row transition, which is how a lost disconnect and a fast replacement heal the same way.

Kick and ban act only inside a running hosted session (`coop/moderation/`). A ban records the
player's id, and their address when the host saw their own (not a relay's), with the nickname
and the reason, in the hosted server's folder. Both are checked right after the identity proof,
before a seat is spent, on every transport, and the ban survives host restarts; the host also
keeps a seen-players file, which the Players page's Seen before tab lists. A nickname is never a ban
key: anyone can type any name.
The kicked or banned player lands at the menu with a modal saying which, under a stable code
([join.md](join.md) lists them). Beside the ban check, the accept edge caps how many
connections one address may open in a window (sixteen per thirty seconds by default, a host
setting), the shape of MTA's join-flood protection (`coop/net/connect_history`).

The host's moderation is a set of commands -- `/kick`, `/ban`, `/banid`, `/unban`, `/tp`, `/tphere`, `/cremate` --
which the Players page runs for the host, as it does `/mute` and `/unmute` ([voice-and-chat.md](voice-and-chat.md#the-mute)).
A friend can be given `/kick`, `/ban`, `/banid`, `/unban`, `/tp`, `/tphere` or the two mute commands by a line in the
server's permission files (`Mods\Multivoid\multivoid_servers\<server>\permissions\users\<their player id>.json`,
LuckPerms' format, e.g. `{"permissions": ["multivoid.kick"]}`; a player's id shows when you pick them on the Players
page's Seen before or Banned tab `[?]`). `/tp <who>` (also `/goto`) takes you to a player, `/tphere <who>` brings one to
you; neither works on a player still joining or sitting in a seat, and each trusts the position the other game reports. `/tp` needs the setting "Cheats"; `/tphere` does not, and tells everyone `[?]`.
Friends can bring one player once in 30 seconds between them ("<name> was brought to somebody 12 s ago. Wait 18 s.");
the host has no limit. A command's reason keeps the characters a nickname may hold: invisible and direction-changing
ones are dropped, letters written right to left stay.
A player who has the cheats right (below) has `/tp` and the free camera with it. The host can allow everyone `/tp` with
`/mv group default permission set multivoid.tp true`, keep it from one player who has the cheats with the same line set
`false` on that player, or deny itself a command in
a file named by its own id. A player whose file sets `multivoid.kick.exempt` (`.ban.exempt`, `.tphere.exempt`, `.mute.exempt`) is safe from a friend.
Nobody but the host acts on a moderator: a player whose own file, or a group other than `default`, gives kick, ban,
mute or the crematorium, when a player the host said nothing about has none of it. A friend's kick, ban, mute, bring
or crematorium against such a player, here or not, is refused: "<name> helps the host run this game: only the host can
do that." A right that the `default` group gives to everyone protects nobody.

Every mute and ban keeps who made it, and one the host made stays the host's. A friend can neither lift, replace nor
shorten it ("The host did this: only the host can change it."); a friend can do all of that to what a friend made, and
the host to everything. A mute that has ended stands in nobody's way. A friend's ban holds the player's id only, never
an address, so it cannot lock out somebody else who plays behind the same one.

`/cremate <who>` sends a player to the crematorium; the Players page has it as **Send to the crematorium...** (it asks
again before it acts). The host opens the nearest cremator's door and orders the player to its firebox, the way `/tphere`
moves a player. The cremator's burn volume taking the player in is the landing: the host then shuts the door and pulls
the lever, unless the machine is already running. From there the game's own cremator does the rest, on the player's own
screen, and the host reads the death from the player's health in the pose stream. A death counts as a cremation only when
the player's pose showed it burning first; it tells whoever ran the command "<name> was cremated.", then ends the
player's session with the code MV-H35, "You were sent to the crematorium." and the name of whoever sent them, and writes
that kick to the moderation action log. The right is asked again as the player lands and before the kick: when the one
who sent them has left, was kicked or banned, or lost `multivoid.cremate`, the player is let go with the door left open,
or, after a burn that already ran, is not kicked. A friend's trip also ends this way when the player has become a
moderator meanwhile ("<name> now helps the host run this game, and stays."); the host's own trip does not ask. **`/cremate` ends in a kick, and `multivoid.kick.exempt` is not
consulted**: the command's own node protects, a player holding `multivoid.cremate.exempt` cannot be sent by a friend.
Nothing is locked: no movement lock and no position lock, since the closed door and the game's burn replace them; the
waits are bounded by counts of the player's own poses, not by a clock. The other outcomes are one line each and no kick:
the player survived (the run ended while the player lived and had stopped burning, or kept burning past the bound), left,
died before landing, died in the cremator but not by its fire, did not land (the order did not apply, or the burn volume
never took them in; the door is left open and the order is never repeated), the cremator would not start, the cremator is
gone, or the sender's right was lost. The command needs the node `multivoid.cremate` for anyone but the host. It refuses
the host, the caller itself, a player who is still joining or not alive, one already on the way, a cremator another trip
holds (the refusal names whom it waits for or is busy with), and a cremator whose burn volume cannot be watched yet.
Other admins holding `multivoid.cremate.notify` are told what was done and how it ended.

The same files can be edited in game with `/mv`, in LuckPerms' `/lp` shape: `/mv user <who> permission set
<node> [true|false]`, `/mv user <who> parent add <group>`, `/mv group <name> permission set ...`, `/mv creategroup
<name>`, `/mv user <who> info`, `/mv listgroups`, and `/mv reload` after editing a file by hand; `/help` lists them
all. The host can run every one; a friend runs the ones the host granted (`multivoid.mv.user.permission.set` and its
siblings; editing a player who is not online also needs that node's `.offline`), and no friend can take one of the mod's permissions away from the host. **Any** `/mv` node that changes a player or a group makes its holder a full admin,
moderators included: with it they can give themselves every right. Each change is written to the files at once. Every admin action that changes something -- a kick, a ban or unban, a teleport, a
server setting changed, a permission edited -- is recorded in `permissions\actions.jsonl` in the server's folder (at 4 MB it becomes `actions.old.jsonl` and a new one starts); a
player holding `multivoid.admin.log` is told of every permission change.
A command rewrites the one file it changes in its own layout, so keep notes elsewhere, not as extra keys in a
permission file.

For the rights a host usually hands a friend there is one shorter command: `/mv user <who> rights <line> yes|no|default`,
with the lines `kick`, `ban`, `mute`, `cremate`, `bring`, `print`, `tool-remove`, `tool-change` and `cheats`; `rights
run` gives the first five, which help run the game, and `rights clear` removes the permanent yes entries of all of them.
Only the host can use it, whatever nodes anyone holds. `<who>` is a number (`#2`), a full id or a whole name, never a
part of one; a name that another player has also carried here needs the number. The reply says when a timed, group,
context or wildcard entry still decides otherwise.

The host's server settings -- today the voice range, `voice.distance_cm`, in centimetres, and
"Allow other mod versions", `net.allow_other_builds`, which admits players on another Multivoid build
([join.md](join.md)), and "Allow the backrooms", `world.backrooms` (see "Another map: the
backrooms" above) -- change with
`/set <setting> <value>` and go back to their default with `/reset <setting>`; every peer follows
at once. When a server setting such as the voice range changes, every player's chat says so. The game's Settings
show each of them, in "Multiplayer: Voice chat", "Multiplayer: Hosting" and "Multiplayer: Co-op rules", and write them the same way. A
friend given `multivoid.set` changes the co-op rules only, for this game, never the host's file, cheat switches or
host settings. A setting that holds a password is never set or shown by command.

### Cheats

With "Cheats" on ([rules.md](rules.md)), the host's Tools window (F1 unless rebound; Items, Events, Creatures, World, Myself, Developer; [ui.md](ui.md)) is the host's in full. `[?]` The
server setting "Let players use cheats", `net.allow_player_cheats`, rules players the host has said nothing about:
`by_mode` (default) gives the Sandbox menu in a Sandbox game, `yes` the menu and the cheat tools in every mode, `no`
neither; other values read as `no`, and the old on or off words are rewritten at the next start. `/set` or
Settings > Multiplayer: Co-op rules changes it; every player is told. What the host set for one player on the node
`multivoid.dev.local.cheats` wins over it either way. The cheats right also gives the teleport (`multivoid.tp`) and the
free camera (`multivoid.dev.local.freecam`), unless an entry on that node says otherwise. Each client is sent its own two answers as grant bits (Source's
`sv_cheats` is a switch alone, MTA's per-right check answers one player). With the cheats right, a client's Tools window gains
the Items, Events and World tabs (and Teleport to the host, a client-local move), and each use is a
`CheatRequest`: a prop name, a count and where (in front of the sender, or at a player), a signed amount of points, or an
event name. The host judges everything and runs the cheat itself; the client writes nothing. It refuses a sender without
the cheats right (an unproved id has none), a name that is not text, a count over 10 or an amount over 100000, an item
the game's own list lacks or whose class does not load, an unknown event, an event that is not Safe or is a story event,
a prop that explodes, and a sender past its budget `[?]` (ten tokens refilled three a second, a request costing one and
a spawn one per prop; a client keeps the same bucket and offers nothing past it, and a request from a world not yet
announced is dropped unanswered). A removal of points stops at zero, and one that would change nothing fails. Each request is
logged on the host with the player's name and what came of it, and the host's chat says what each player did;
the player is told the result (`CheatResult`). A spawned prop is an ordinary host spawn, expressed to every client by the prop lane; a credit
is mirrored by the balance lane; an event is broadcast by the event watch.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| pose, vitals, ragdoll | that peer | a sender-authored stream, never gated on receive |
| the display name | the host | assigned for uniqueness; every peer adopts it |
| nameplate visibility, colour, skin | that peer | a preference, relayed to all |
| the hand item, the flashlight | that peer | on change, mirrored for display |
| damage from contact | the victim's machine | other bodies' impact entries are cancelled |
| damage from enemies | the host detects, the victim applies | a reliable relay to the hit peer |
| death and revive | that peer | the native chain; the run-ending travel refused by its author |
| a trip to another level | that peer, refused | a session holds one world: `coop/player/run_end_travel` refuses the six sites' travel from it, tells the player and clears the site's black screen, pause and blanked slot name; a clip's maps are visited in place |
| sleep | each peer sleeps natively; each peer reports its rest state, the host relays it and its own sleeping flag; a client's nightmare roll is the mod's, at the host's pace | |
| inventory | that peer; the host stores it | never on the wire as gameplay |
| roster, kick, ban | the host | rows asserted as state; a ban by id and address at the identity proof |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `PoseSnapshot` (stream) | each peer | position, yaw, pitch, head delta, speed, state bits, three vitals, and the mover the player stands on (a base id and the offset from it; the host checks the claim) |
| `RagdollPose` (stream) | each peer, while ragdolled | pelvis transform and velocity; a velocity over its cap is scaled down to it and the pose kept |
| `Join`, `RosterRow` | each peer; the host | identity, nickname, skin, preferences; who occupies each slot |
| `SkinChange`, `NameplateChange`, `NickColorChange` | each peer, relayed | the three preferences |
| `HandRecord` | each peer to the host; the host to all | a held item's own save record, chunked, for its hand mirrors |
| `HandItem`, `ItemActivate` | each peer, relayed | the held item's class, its actor's name and its hold slot's item name (the key of the game's item tables); the flashlight state |
| `FireExtState`, `FireExtIntent` | the host to all; a client to the host | a world extinguisher's thrust and charge, a player's spray; a client's spray on or off, and its damage to a copy asked of the host |
| `PlayerHit` | host to the hit peer | a parked creature's hit on the peer's puppet: the verb (addDamage or punch) to run on its own player |
| `SleepState` | a client to the host; the host to all | a rest state with its bed (awake, resting, dreaming); the host's sleeping flag; one peer's rest state relayed |
| `BulkBegin`, `BulkChunk`, `BulkEnd` (the Profile type) | both | the per-player profile (items, what its containers hold, vitals, standing spot), pre-world |
| `TeleportClient` | host to one peer | a placement; the administration action, not the join |
| `CheatRequest`, `CheatResult` | a client to the host; the host to that client | one cheat a player asks for (spawn props, change the points, fire an event) and what the host did with it |
| `AtvPartIntent` | a client to the host | one piece of work on an ATV's wheels or spare, which the host judges and runs on its copy ([vehicles.md](vehicles.md)) |

## Late join

The puppet spawns on the first pose that arrives. The roster rows, skin, nameplate and colour
preferences are in the set of messages a host may send before the joiner's world exists, so a
choice made during the load is not lost. Hand items and item states are replayed to the joiner
at its ready edge. A joiner is sent the host's sleeping flag and the rest state of every peer
that is not awake. A joiner that rests before the host holds its world ready has that report refused, and repeats
it each time the host's sleeping flag reaches it, which the host sends once it holds the joiner ready. The inventory is seeded before the world. A peer's death state is not seeded; a joiner sees a
dead peer through the ragdoll bit of its next pose. A joiner who holds a counted item (a gas can, a cement bag, a concrete bucket) is counted from its first profile: the hold arrives in the profile's hand record, an entry stands over any later claim, and a pour before the count exists waits for it (see [fuel-machines.md](fuel-machines.md), What an item holds). A rejoiner finds its entries standing, its stored profile rewritten to them, and the keys the host overrode sent again at its ready edge.

## Known limits

| Limit | Evidence |
|---|---|
| A remote player casts no shadow from any light, as a real player's own body casts none on its own screen: the game turns that off for a player, and a puppet follows it so its flashlight is not shadowed by its own body | `[V]` `ue_wrap/actors/puppet_spawn` sets `SetCastShadow(false)` on both body meshes; `harness/autotest/autotest_beam_look.cpp` |
| No chat line announces a death | `[V]` `coop/comms/chat_sync` carries no such kind |
| After a revive the player can drift horizontally from where it woke, metres over seconds; the cause is unmeasured | `[V]` `harness/autotest/death_state_probe.cpp` reads the position back |
| Damage a puppet takes on another machine is dropped by design; only the victim's own contacts count | `[V]` `coop/player/player_damage` |
| A puppet's gravity gun component shoots for no one: its tick read this machine's player, so each other player added a shot and a recharge of its own | `[V]` `coop/player/puppet_gravgun` (on the fork's build: two clicks in one recharge shot twice with two others joined, once after); the drill is `coop/dev/puppet_gravgun_drill` (its rig proof is owed `[?]`) |
| A third-party bundle pak cannot be discovered: bundle membership is a fixed table | `[V]` `coop/player/skin_registry` |
| A ban is by player id and, on a direct link, by address: a banned player with a new identity key who comes from a new address or through a relay is a new player, and an address ban refuses whoever shares that address | `[V]` `coop/moderation/ban_list` |
| The connection cap is by address too, so players behind one router share it; over a relayed internet route it counts by the identity a peer proves, so a peer that rotates its identity there gets a fresh count each time | `[V]` `coop/net/connect_history` on the direct lane; `[RD]` on the internet lane, from the transport's source |

## Code map

| Concept | Files |
|---|---|
| the remote player and its engine actor | `coop/player/remote_player`, `coop/player/peer_ragdoll`, `ue_wrap/actors/puppet` |
| the per-slot puppet lifecycle and drive | `coop/player/puppet_drive`, `coop/player/puppet_body_yaw`, `coop/player/puppet_footsteps`, `coop/player/puppet_carry_drive` |
| the local player's outbound streams | `coop/player/local_streams`, `coop/player/movement_ledger` |
| identity and the roster | `coop/player/players_registry`, `coop/player/roster_ledger`, `coop/player/roster`, `coop/player/nickname_arbiter` |
| name, colour, nameplate | `coop/player/nameplate`, `coop/player/nick_color`, `ui/nameplate_widget` |
| skins | `coop/player/client_model`, `coop/player/skin_registry`, `coop/player/skin_effects`, `coop/player/local_body`, `coop/player/skin_preview`, `ui/skin_thumbs`, `ui/mod_settings/mod_settings_profile`, `assets/paks/` |
| held and toggled items | `coop/player/hand_item`, `coop/player/item_activate`, `coop/player/flashlight_click_sound` |
| a held item's record on its mirrors, and what the host counts of the player's items | `coop/player/hand_record_sync`, `coop/items/item_contents` ([fuel-machines.md](fuel-machines.md)), `coop/player/player_profile_store` (the amender) |
| an extinguisher's foam | `coop/props/fireext_sync`, `coop/props/fireext_thrust_sync`, `coop/props/fireext_runaway_ask` |
| damage and death | `coop/player/player_damage`, `coop/player/death_revive`, `coop/player/run_end_travel`, `coop/player/ragdoll_gate` |
| no trip to another level | `coop/player/run_end_travel` |
| leaving during an event | `coop/player/leave_in_event` |
| sleep | `coop/player/sleep_sync`, `coop/player/sleep_rest`, `coop/player/nightmare_roll`, `harness/autotest/autotest_nightmare.cpp` (the drill) |
| another map (the backrooms) | `coop/player/level_visit`, `ue_wrap/world/level_instance`, `harness/autotest/autotest_level_visit.cpp` (the drill) |
| inventory | `coop/items/player_inventory_sync` |
| moderation | `coop/moderation/moderation`, `coop/moderation/ban_list`, `coop/moderation/seen_players`, `coop/moderation/mute`, `coop/moderation/mute_list`, `coop/commands/moderation_commands`, `coop/commands/mute_commands` |
| tests | `harness/autotest/autotest_death.cpp` (the drill) + `death_state_probe.cpp` (the reads it and `autotest_runend.cpp` share), `autotest_damage.cpp`, `autotest_playerdmg.cpp`, `autotest_ragdoll.cpp`, `autotest_puppetframe.cpp`; the hurt tint drill (`coop/dev/hurt_tint_drill`, two players, red arm) |
