# The signal workstation

## Purpose

The game's core loop: catch a signal from space on a dish, tune it, download it, watch the
detector, save it, play it back, move it onto a drive, refine it, and file it on the laptop. How
every stage keeps each peer's screens and progress identical, who owns which field, and the parts
of that loop that still diverge. The upgrades that parametrise the machine are here too, because
they are its missing input.

## How it works

### The native pipeline

One desk actor holds four panes and the whole download machine. A sky-signal director rolls
signals into space; a dish aimed at a signal's coordinates catches it; at the desk the player
animates a frequency-filter offset and a polarity angle, and how close each is to the signal's
truth sets the download speed, while a wrong polarity direction halts it. The download integrates
a rate each tick that folds the frequency and polarity match, the detector needle, a noise term,
the upgrades and the servers; the detector needle integrating to one makes the signal savable.
Saving mints the signal an id and appends it to the deck list; the deck plays it back; import and
export move a row between the list and a drive; the refiner pane processes a loaded signal level
by level, with world triggers at the top; the laptop's database files what the deck saves; the
tape caddy accrues two reels that the daily task grades; and every catch slews all twenty-four
big dishes to one target. Two terms of the rate formula and the dish slews were per-peer
randomness, which is where the divergence came from.

Every desk verb dispatches inside the Blueprint. The lanes poll the resulting state rather than
intercepting the verb, because the state is what the other peers need and a watch fires only on
the machine that ran the body. The desk's keyboard enters through one widget's
key router, the one seam the engine dispatches, and the desk's sounds are played by
presser-local paths, so the effects are forwarded at the native audio seam.

### The four shapes, chosen per field

The desk is mixed ownership, and a blob sync of it fuses a passthrough field with a host-owned
one and diverges. Each element picks one shape:

1. **Poll and delta.** State that is inert once set (a toggle, a knob value): a per-field poll
   detects the presser's change and sends a delta; the host applies it and relays it to every
   peer but the originator. Shared last-writer state.
2. **Intent, host performs, state comes back.** A once-only action with a shared consequence:
   the catch, a saved-signal append, a slot insert, a module plug.
3. **Host-run simulation.** The host owns the tick and every roll; the client suppresses its own
   accrual and overwrites its local state with the streamed outputs.
4. **Claim and owner stream.** One occupant streams a continuous quantity while inside a screen;
   the next enterer adopts the last state.

### Occupancy

The eight enterable devices admit one peer at a time. Entering dispatches inside the Blueprint,
so each peer polls the player's active-interface field for the edge; the host arbitrates a
first-wins claim table, a client claims optimistically and force-exits if the host answers that
another slot holds the device, and a second peer's press is denied with the game's own denied
sound (`coop/interactables/device_occupancy`). The open screen claims on its edge, and a lane (a feature
that must keep a claim after the screen closes, as a notebook does until the host has its text) may hold it too, and
the host may end a claim whose holder does not answer its request; the
desk's physical buttons never set it, which is why the input lane below is claim-free. Nor are they denied: the
desk is one actor for every console on it, and only its coordinates button enters the screen, so a press is refused
only on that button, and the import and export, processing and analyzer buttons work while another player is in the
coordinates view `[V]` (by hand, on the rig).
While a peer's ping runs, the host keeps the desk claimed for that peer after it leaves, so no
other aim moves the dots its machine is consuming. A pinger knocked down (a faint, a KO, a death)
stops holding it: its ragdoll left the desk as any exit does, and the next player can sit while the
machine runs on `[?]` (`harness/autotest/autotest_seat_ragdoll.cpp`: the host faints mid-ping, or a client faints or
is killed, and the desk's hold reads free once the host's reconcile has run twice after it saw the knock-down; before
the change the next player was force-exited until the ping ended, 13 s; an exit mid-ping keeps the desk to the ping
run's end, and a faint without a ping frees any device). Its red, `dev.occupancy_pinger_down_off` on the host, disables
the whole latch, so it proves the combined route and not the client-death record alone. The knock-down is read at the
host's 250 ms reconcile, which stays a poll because the ping attribution it runs on is itself polled off the desk
machine's flag; the host's stand-up has no watchable announcement. A client's death rides the pose stream's life edge
(`coop/player/puppet_events`), recorded by `device_occupancy` and read there `[?]`. A peer dead when its puppet appears
raises that edge from its first pose once its world is ready; a pose before that is held as unknown. A fall also ends
every physical claim the faller holds (a lane's too), on the fall's own edge and never on a timer: the rising edge of the
pose stream's ragdoll bit, the death edge, or the host's own `ragdollMode` (a watch of the script gate); a player's own
tick also exits an interface a fall left open, each tick it stays down, and drops its claim, and tells each lane its claim
is to end (issue #61) `[?]` (`dev.seat_ragdoll_stale` opens the device again in the step of the fall, and
`dev.seat_ragdoll_reclaim` has the host enter the freed device; the red, `dev.occupancy_knockdown_off`, must fail them). What such a pose
carries is logged once per slot and not yet read: the sender sends full health until its save resolves, and `[?]` that it
never sends zero. The edge's truth table is a selftest on pinned poses.

### The desk: inputs, the simulation, the cursor, the sounds

Every input-class scalar (knob speeds, filter toggles, polarity direction, volume, the selected
row, the target level, the unit power toggles) is polled four times a second and sent as a
field-granular delta (`coop/interactables/desk_input_sync`); receivers apply it through the
field's native side-effect path and prime their own poll baseline for that field, so nothing
echoes. The frequency and polarity dials' speeds are read every frame instead, so a scroll leaves
at once and a nudge shorter than the poll is not lost. While a peer turns a dial, and after it
stops until the host's stream shows where it stopped (a second and a half at most), that peer keeps
its own desk's offset and match for the dial rather than the stream's; at its stop it sends the
offset, which the host takes, clamped to the range the desk's tick holds it to, and its stream
carries on. The dial answers the turning hand without a round trip, and every peer settles where
it stopped `[?]` (the desk dial drill, `desk_dial_drill=turn`: a client turns the polarity dial three times by wheel
notches and says in the lobby chat where its own dial stopped, and at each line the host's dial must be at rest and read
that offset; its red is `dev.dial_handoff_off`; first rig run pending). The change's first measurement, with a probe
since removed, three peers, each client turning a dial by wheel notches, then the second client the first's dial while
the first turned the other; the before arm was the build without the lane: the turner's display moved in 10 to 51 ms and
did not move past its stop, against up to 523 ms past it before; the host moved in 33 to 66 ms,
against 239 to 282; the other client in 120 to 180 ms, against 251 to 269; all three settled on
the same offsets in both arms, and an earlier two-peer run lost a 150 ms nudge before. The cost
is one delta per notch rather than four a second at most, and a stopped offset per stop: the four
turns' DeskInput deltas, counted where received, went from 63 to 135. One player turns a dial at a time: a notch adds
to the dial's one speed, so two players turning it at once left it spinning on every peer when both had turned back
(speed 6 against 0, the dial still climbing 8 s on). The host gives a free dial to the first player whose speed reaches
it and says so (`DeskInputField::DialHolder`); every peer then takes only the holder's speeds and stopped offset, and
another player's own notch is put back on its desk at once, with the deny click and a line naming the holder. The holder
lets go with its stopped offset, its leave (which also leaves the dial at rest, the way an MTA element keeps its state when its syncer goes), or 3 s stopped without one; a joiner is told the holders, with the holder's speed, at its world-ready `[?]` (`desk_dial_drill=same`, three peers: the
first client turns the polarity dial up and holds, the second turns it down against it, and the host's dial and the
second's keep the first's speed; then the first turns back to rest and the host and the second read rest, the host at the
offset the first stopped at; its red is `dev.dial_holder_off`; first rig run pending). The change's first measurement,
with the probe since removed, had both clients turn the frequency dial 40 ms apart, the second's turn inside the first's:
the dial followed the first alone, the second's one raced notch refused by the host, and it stopped at speed 0 on every
peer. The cooldown charge is detected as an upward jump, and the same jump classifies the
quick-scan, whose accepted-branch effects the mirrors replay.

The signal view's settings ride the same poll: the two bounds of `remapValue` and `visualizerMode`, graph or
spectrogram, the red button the spectrogram module unlocks. A bound repaints through the game's `updRemap`, and
the mode through `setCanvas` and `endCanvas`, the pair the button's own body runs; a joiner adopts all three with
the desk scalars `[V]` (`harness/autotest/autotest_desk_view.cpp`: set before a join and changed from each peer,
read the same on both after every step; the verbs by reflection, the buttons' own routes into them `[RD]`, and
the drawn image not compared).

The refiner's cap label is the cap button's tag (its hover, `Cap level [N]`, or the line asking for the Auto
Processing module) and the screen's cap text (`[N]`, or `NaN` without the module). The game writes it only from
the cap press and the desk's `upgraded_pcUpgrades`, so a cap level from the wire, a join adopt, or any module plug
or unplug, the peer's own included, left it showing an old level. Each of those now runs `upgraded_pcUpgrades`
(`ue_wrap/desk/console_desk` `RepaintCapLevel`), whose other writes re-derive only what the save's upgrades say;
it is owed while the screen widget is not assigned, and the desk's own `ReceiveBeginPlay` (the one write of that
field) runs it `[?]`, read from the Blueprint, not yet run; a repaint that still cannot run stays owed and runs at the
desk's next watched event (a local cap press, another cap label repaint), all watched by
`coop/interactables/desk_input_sync`. The label itself `[V]` (`harness/autotest/autotest_cap_label.cpp`: the join,
then each peer plugging and pulling the module (the client walks to the desk, uses a module the host hands it and
asks the host, not yet run `[?]`) and pressing the cap with and without it, the tag and text read the
same on both peers after every step, read once when the actor's level and module arrive; the first check that fails
says `FAIL` and no later step runs). A desk loaded from a save is restored by the gamemode's load (the desk's
`setData`, which writes the cap level and the modules back and repaints no label), and on a host that runs before the
lanes install, so no watch of the host can see it; the lane's start apply is the answer, as for every lane: at the
first tick with the desk resolved after a session starts, and again after the host's last client leaves, `desk_input_sync` repaints the label (`desk_input: the cap label
repainted at install`). The drill's `saved` arm `[?]` runs the host on the rig's own save with a client joining, and
both peers' labels must be the host's loaded level and module. The reds: `dev.cap_label_repaint_off` drops every
repaint, `dev.cap_label_install_repaint_off` (the host, `saved` arm) only the start apply; which of them FAIL is read
from the rig runs, not stated here `[?]`. The join's adopt has no red of its own: a cap change the host makes after its world is taken reaches the joiner live, and the
live apply repaints the label, so a joiner without the adopt's repaint would still show the right label there. The
repaint owed at the desk's BeginPlay (a state that reaches the desk before its screen widget exists) has no red
either: no run has made it owed `[?]`.

The download simulation runs on the host only (`coop/interactables/desk_sim_sync`): the host
rolls both random terms and streams the output vector (decoded, the needle, the rate, the
frequency and polarity data and offsets, the cooldown) unreliable, about ten times a second, and
the client interpolates it and overwrites its own accrual, whose garbage the overwrite hides. The
triangulation ping is a latent state machine gated on a flag; it runs on one machine, the
presser's. Receivers keep the flag clear (setting it woke a phantom parallel machine), while the
presser streams the stage and three accumulator values at 10 Hz. The host validates the desk
holder and names the pinger in each packet it relays; a mirror writes the values once per packet, and
the host ends the scan on every client when its pinger leaves.
A desk hold covers the pinger's run so nobody else can claim the desk mid-ping.
The run is the pinger's presentation, and its verdict is the
host's (`coop/interactables/desk_ping_sync`): at stage 3 a client's gate refuses the verdict and
sends its view and triangle, the host checks the claim, the running ping and the triangle and
primes its own machine, whose next coordinate process rolls the verdict, and the outcome reaches
every peer through the normal lanes, the catch as the pinger's and the find on its profile. A client's
cheat-menu insta-catch crosses the same way and runs as the host's own, where the host's game lets a player cheat.

The coordinate-panel cursor is a sixty-hertz unreliable stream from whoever is moving it,
interpolated on the mirror and written as a pure memcpy the widget repaints
(`coop/interactables/desk_cursor_sync`). The sounds the presser hears (key clicks, verb beeps,
the fail tone, the cursor and ping loops) are forwarded at the native audio seam, the component's
play and activate calls, as effect events (`coop/interactables/desk_snd_fx`); the two loops are
state and are re-sent to a joiner from the components' ground truth. Each plays on the desk's own component, so the
player at the desk hears exactly what single player plays, through the component's own falloff, the game's `att_default`
(full within 5 m, fading over 150 m; the cursor loop `corrds_loop` has none). That falloff is no use to another player's
replay of the same sound: it was heard across the whole base, the cursor loop across the whole map. So a replay of a
peer's desk sound holds a near falloff (full within 3 m, silent past 20 m, `coop/props/prop_sound`) for that play only
and the component is given back what it held (`coop/interactables/desk_snd_fx`, `ScopedNearFalloff`) `[?]`. The probe
(`coop/dev/deskaudio_probe`, row `deskaudio_probe`, both peers) has the client press a desk button; the host reads the
replayed component at the replay and says `rig: VERDICT deskaudio PASS` when it is spatialized at the desk and holds
the near falloff, `FAIL` otherwise; its red is `deskaudio_att_off` `[?]`. That the fade is heard with distance stays
for a listener's ears `[?]`.

A liquid on the desk shorts it: a thrown liquid's projectile (`grimeProjectile_C`) that strikes it and a sponge
bucket's pour that overlaps it call the desk's own `shortCircuit`, which sparks for about ten seconds and then puts
the base on solar power. Both ran on the peer whose liquid it was alone, so the host's power and every other desk
went on as before. A script-gate watch on the desk's own `shortCircuit` sees every call of it, the liquid
Blueprints' and ours, and reads the flag `shortCircuiting` before and after the body: a short that began on the
host goes to every client; a client's call is cancelled at the gate and asked of the host, which checks the sender's
world, that it is alive, that it stands within the desk lanes' reach (400 uu, which the authority pads with the pose's
lag and the desk's bounds) and its budget (a burst of two, one per five seconds), and runs its own desk's
`shortCircuit`. A client that hears the host's short runs its copy's, so a client's desk sparks only by the host's
word, and a desk already shorting is left alone, as the event's own guard leaves it. A refused ask is answered to its
sender alone with the host's state (`on` 0, or 1 when the host's desk already shorts), and an ask nothing answers is
dropped after ten seconds; a state that finds no desk on a client is held until the desk resolves
(`coop/interactables/desk_short_sync`) `[?]` (`harness/autotest/autotest_desk_short.cpp` walks the client beside the
desk with the director and shorts from there; the rewritten drill has not run yet). A joiner whose world is
up while the host's desk shorts is told at its ready edge and its desk shorts from the start, so its power-down comes
up to ten seconds after the host's `[?]` (the `join` arm of the same drill: the rejoined client must have had its
desk shorted by the host; its red is `desk_short_replay_off`).

### Signals, the catch, the dishes

The sky-signal set is rolled on the host only; a client kills its own roller timer, keeps its widget
lifetimes wire-driven and reconciles its set to the host's snapshot
(`coop/interactables/console_state_sync`, which also carries the desk's live-visible scalars, the
committed dish-aim coordinates and the eight one-shot log lines). A catch is the host's event,
its verdict rolled there, whose identity half (the caught data, the sky-row delete, the catch's own
two writes to the download machine) is replayed on every client
(`coop/interactables/signal_catch_sync`); the host's unprimed change edge is the authority, because
a claim-gated detector lost a live catch to the hold's own release. The dish theater is host-only:
the client's dish simulation is parked, and the host's dishes slew natively and it streams the poses
of all twenty-four, and a client plays a slew's sounds from that stream, since its own body does
not run: the hum from the slew's order (the stream's moving flag rises with the host's, before its
random wait) and the motor once the dish moves, the clunk and motor off when an axis stops, and at the end the fade and
the last one-shot (`coop/interactables/dish_sync`); the download machine's arm and reset are the host's too: its desk's
`formDownload` and its gamemode's `deleteActiveSignal` each reach every client, which runs the same
verb once, whole, with the host's decoded and polarity written into it, and refuses its own
(`coop/interactables/download_arm_sync`), so the object renderer's `begin` and the signal camera's
trigger run on each peer as they run on the host; and so is a dish's precision: the host sends its
changed dishes' values and a joiner all of them, and a client's copy holds the host's values,
whatever moved it off one (a mirrored lightning strike's hit) put back at its poll, before the
gamemode averages the dishes into the rate its desk downloads with, and before a player's verb reads
them. A client player's own two verbs are the exception, the toolgun's calibration tool and the
uncalibrator: they run on its copy and send what they changed to the host, which performs what it
can and answers with the live dishes named, to all once it performed any and to the author alone
otherwise (`coop/interactables/dish_calib_sync`).

### The deck list, playback, the refiner

The deck's saved-signal list is shadowed on every peer as content-hashed rows, diffed once a
second under the append-at-tail invariant, and mirrored as appends and content-keyed deletes
(`coop/interactables/signal_sync`, `coop/interactables/signal_wire`). Playback is a
presser-authored edge at the audio seam: the only activate site in the desk is the play verb and
the only deactivate is stop, so an organic activate is "someone started playback" and any peer may
stop (`coop/interactables/deck_play_sync`). If play arrives before its saved row, the receiver waits up to
five seconds. When an append makes the selected index available, the receiver plays it once if the deck
is active. A newer play replaces the request. A stop at the same or a higher generation cancels it
and ends an older signal still sounding there; the wait also ends with a world change, the sender leaving and a disconnect `[?]` (`coop/dev/deck_row_drill`: the host saves a signal and plays it
at once; the red `deck_row_wait_off` drops the early play).

A client's press on the desk's save family -- SAVE and
DELETE, the deck's drive button and send, the refiner's upload, start and stop -- is refused on its
machine and sent to the host, which replays it with the presser's puppet when what the button acts
on matches its own desk; the profile stat it makes goes back to the presser, and its hints, glossary entry
and sounds go back as `RequesterFeedback`
(`coop/interactables/desk_verb_intent`, `coop/requester_feedback`). Two signals' saves mint a visitor on the host, the TARDIS
outside and a Duende on the base toilet; both are shown to every player, joiners included, and the TARDIS leaves everywhere
once a player's body enters the host's sphere, a client's own sphere being refused (`coop/world/screen_visit_sync`,
`EventCue` 166-168). `screen_visit_drill` mints the two itself, not by a desk save, and of the players sends only the guest
in slot 1 into the sphere. `[?]` The refiner has one
simulator, the host's machine: a client's own `comp_start`, its join's restore of a saved decode
included, is refused, and a decode a client's start began is that client's, its completion gloss and
processed signal sent to it. The host streams the refiner's state while decoding, on its edges and on
each completion; a client is a passive mirror that paints what nothing native repaints
(`coop/interactables/comp_sync`).

### Drives, racks, modules, tapes, the laptop, the database

The drive chain is idempotent per-slot state lines any peer announces and the host canonicalises
(`coop/interactables/drive_sync`); a drive's recorded row is the host's: it goes out when the drive's
own `upd` runs on the host, a client puts back any other row its copy of a drive takes once it holds
the host's row for it, and a drive a client brings into the world (a birth, a re-placement from its
inventory, a container or its hand, one it holds that the host never saw) sends its row to the host,
which takes that one row from that client and answers any other client row with its own
(`coop/interactables/drive_payload_sync`);
the eraser's delete, pressed on a client, runs on the host, and every press and wipe of the host's
eraser shows on each client's own eraser (`coop/interactables/eraser_press_intent`); the
rack is presser index-operations the host terminates, a full canonical array back, and a deny
ring for races (`coop/interactables/drive_rack_sync`): a take that lost a race is reaped by the host, by the row its
drive sends, whichever comes first, through the host's own destroy, so no copy of the loser's drive stands
(VOTV-MP/Multivoid#210), the row-first order measured by `coop/dev/drive_deny_drill` `[?]` (its red,
`drive_take_reap_off`, leaves the drive standing). A box that goes holding drives (a pocket destroys it) leaves its
rows with the host under its save key, and the box the host spawns from a client's placement of it (the client took it
out of its inventory; the drop intent names the key the pocket parked) gets them back at the lane's first sight of it,
before its canonical goes, where the host's empty rows had emptied it on every peer (VOTV-MP/Multivoid#192): a new box that
merely reuses the key keeps its own rows `[?]` (`coop/dev/drive_box_drill`, a drive box through the inventory and its
`reuse` arm; the reds, `drive_box_restore_off` and `drive_box_placed_gate_off`, leave the placed box empty and fill the
new one). A held box carries up to 16 signal rows. Their photos count toward the
[hand record limit](players.md#what-the-player-holds-and-toggles) `[?]`. A slot freezes the drive it takes, and only a
grab takes one out -- the drive ejects itself, and the grab unfreezes it -- so a peer applying
another's eject leaves the unfreeze to that grab's own hold, which reaches the drive through the prop
lane: its first pose unfreezes the copy, and its release leaves the holder's flags
([props.md](props.md)). An insert ends the hold of whoever carried the drive in, so a late pose of it
cannot pull the drive back out; a drive a conflicting line ejects is unfrozen with the eject, since
no hold follows it. The desk's physical modules sit in slots, its radar panel's four among them, so the
radar's colours, alarm, drawing, radius and sweep modules are every player's. A type
may sit in more than one, so a plug and an unplug each name their slot. The host takes the module
that is used: a client's game writes nothing and asks, naming the module's own prop for a plug and
the slot with its type for an unplug. The host judges the ask on its own panel; it fills the slot and
ends that prop, or empties the slot, makes the module and gives it to the asker's hand, and sends the
desk's and the radar's arrays to every client, which plays the slot's sound. Every ask is answered. A module a client
just threw or kicked asks for the slot it touches in its flight; any other that touches a slot by itself is the host's game's to take
(`coop/interactables/physmods_sync`, `physmods_ask`, `physmods_judge`). With the save's cold swap rule on, a module that meets a slot
of a desk that is on blasts at the player who puts it there, by hand, by a throw or by a kick, once for
each touch as in the game, and every player sees the blast `[V]`. The host decides: a guest asks it
for the blast at their own body, which it performs while its own desk is on (`coop/world/explosion_request`), and it leaves to the
guest a touch of a module that a guest holds, syncs or moved last (`coop/props/module_hand`) `[V]`. A
host with no guest runs the game as it is `[?]`. The limits: a module that a guest carried, let go and
that falls into a slot by itself blasts nobody `[V]`, and neither does one a guest had last that the
host moves without taking it in hand (a kick, the hook, a swing, the broom) `[?]`; a module a guest's
broom pushes in blasts at the host's player, unless a guest had moved it before `[?]`; one module can
blast two players when the host takes it up before a guest's first pose of it has arrived, or when no pose of a very short hold arrives
`[?]`. A three-peer drill counts the blasts of a press, a use, a drop, a throw, a module that falls in and the host's own
put (`coop/dev/desk_blast_drill`, see [testing](testing.md); passed with two guests) `[V]`. The four back plates over those slots are the host's: a
client's unbolt or bolt, its take-off and its plate set back on its lid are refused and asked of the
host (`CoverIntent`), which judges the reach and its own desk and runs the change there. A take-off's
plate is the host's prop, spawned where the plate was and given to the asker's hand
(`coop/props/hand_give`); no desk sets it back until it has been held off its lid, and a client's desk never sets a plate back itself (it asks)
once the plate it holds has left its lid and comes back to it. The host sends the plates on change and to a joiner (`CoverState`),
and a client writes them and repaints through the desk's own `updPanels`; the same lane carries a
transformer station's door, swung through the station's own `openDoor` (`coop/world/cover_sync`)
`[?]` (read from the log-only probe the cover drill replaced (`harness/autotest/autotest_cover`, `cover_drill=run`), until the drill's run says it: a client's unbolt, take-off, set-back and
bolt each ran on the host and showed on both desks, a client's door press swung both doors, and the
host's own unbolt and door reached the client). The tape caddy's reel slots are presser-authored edges, and
its accrual is deterministic and clamped, so instead of a park the host re-snaps it once a second
(`coop/interactables/tape_caddy_sync`). The stationary PC's power is the host's: a client's press of its
button is an intent the host performs (`coop/interactables/laptop_power_intent`), and the host's level
is followed on every client with the game's own press (`coop/interactables/laptop_power`) `[?]`. Its
disc slot is the host's like a server box's, a peer's
insert or eject a claim the host's canonical answers (`coop/interactables/floppy_slot_sync`); its
file buffer is edit-script batches the host anchors and answers with a canonical
(`coop/interactables/laptop_buffer_sync`), on the slot's lane and tagged with the slot's generation,
so a batch or a canonical made on one disc never lands on another, and the disc crate is a stack of tail operations with
a deny that reaps the author's just-spawned disc (`coop/interactables/floppybox_sync`); a box that already holds
discs when the host first sees it is sent whole (drill `floppy_fill_drill`, red `floppybox_fill_off`). The
laptop's signal database is a content-hash multiset with a host-canonical order, because the
store has a move verb; each of its writers -- the laptop's add, remove and move, and the rename
window's commit -- is watched at the script-body gate, and its exit sends what it changed, a
rename as a delete and an append with the order line that keeps the row in its place
(`coop/interactables/meadow_db_sync`). The signal servers' break-and-fix
simulation is host-owned: a client refuses its boxes' break and fix verbs, its player's repair runs
on the host, and the state comes back as rows (`coop/interactables/serverbox_sync`).

### The SAT console

The game gives a machine one SAT console terminal, the widget every SAT console panel in the world
shows; a panel points it at its dish, or at ROOT, and records itself as the panel last used. In coop
each console is its own terminal. A line typed at a console whose command rests on the shared world
-- a dish's calibration, a floppy's export or eject, a gift box, a server's or a tower's state, the
debug and joke commands that spawn or destroy things -- or that only prints, as `debug help` and the
"err" of a line no command names do, is refused where it was typed, the host's
own player included, and run on the host with the terminal's context: its dish or ROOT, its name,
and the panel last used, which names the console. The host keeps a terminal of the game's own class
for each console, never shown, and runs every line typed at that console there, so a command happens
once, in the host's world, at its own console's dish and server, and its results cross by their own
lanes. A muted player's line reaches the others only when every word of it is the game's own, a command with a real
server's or dish's name included; any other is answered to that player alone, who is told so (`console_drill`, its print
part; red `sat_mute_off`). A console that is busy holds only itself: another console takes a line at the same time. One
player at a time uses a console: the occupancy claim is that console's, `sat_` and its panel's name
(`coop/interactables/device_occupancy`), so a second player is refused with "<player> is using the
SAT console <dish>" while players use different consoles at once. A long calibration that writes
what another console's running one writes is refused on the host, the asker told which console runs
it: `sd.calall` writes every dish, so it waits for every other calibration, and `sd.cal` writes its
own console's, so it waits only for an `sd.calall`. Every other command runs at each console on its
own: a read, one that finishes at once, or one whose effect is its own console's server, as
`sv.request` and `sv.eject` are. A console's command is the console's, not its typist's: a typist
that ragdolls out of the console or leaves the session leaves it running, the console busy and its
lock held until it ends, and a player back at the console, or a joiner, gets its lines and busy
state. The host reads a console's lines and busy state only when its terminal's own watches say they
moved -- a print, or the end of a body, which every latent continuation resumes -- and a console
busy for ten minutes is taken as stuck: its terminal is discarded, which stops its command and frees
its lock, and the console's next terminal starts from its lines. Each console's printed lines and
busy state go to every peer, and a machine's terminal shows the console its player last walked up to
or used (`coop/interactables/sat_console_box`; another player's step before a console is refused on
this machine, where the game would name that console on this terminal): that console's lines, then
whatever this machine prints itself after them. Moving to another console shows that console's lines
and state; coming back shows what the terminal held there, its own answers and alerts included, with
the console's later lines behind (`console_drill`, its print part; red `console_view_off`). The world's broken-device alerts are the host's: each prints once on every player's
terminal, whichever console it shows, and stays in the ROOT console's lines (`console_drill`, its
alert part; red `alert_terminal_off`).
A line runs only once its console's terminal is idle and set to the dish, name and panel the line
carried; a busy console answers it busy, and a dish or a named panel the host cannot resolve, or an
init that fails, answers it err rather than running it against another context. A line is never
re-run on its own, since a command such as an eject has an effect in the world. A line whose effect
is the typist's own -- its compass, its log's clearing and scrolling, the desk's radar filter and
sounds on its machine -- runs where it was typed, and shows on that typist's screen alone
(`coop/interactables/sat_console_sync`, the command table in `coop/interactables/sat_console_table`).

### Upgrades

The signal upgrades are one persistent struct of eighteen levels that parametrise the download,
ping, coordinate, refiner, radar and detector simulations. They are the host's: it sends the
struct whole on any change and to a joiner at its world-ready, and a client's purchase is an
intent the host prices and pays (`coop/interactables/upgrade_sync`; the purchase is on
[base-computer.md](base-computer.md)). The ATV's physical modules are on [vehicles.md](vehicles.md).
A module row is not a level of the panel's arithmetic: a client's press of one is cancelled at the script-body gate
and goes to the host as an intent, and the host presses its own copy of the row, whose body charges the balance
(`coop/interactables/upgrade_sync`). The row numbered 27 writes the triangle level at its 400 credits; ten indices
(12-19, 22 and 23) have no store, as the row's getLevel and setLevel switches select a temporary of the button's own for
them, so a press charges its price and holds no level, as in single player (the switch read; row 23's 30 credits
measured). Nine of the ten have a row on the laptop's panel, since no widget carries 12 (the panel's widget tree).

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a screen's occupancy | the host arbitrates | first claim wins; a client claims optimistically |
| desk input scalars | the last presser | polled deltas, relayed except to the originator |
| the download simulation, the needle, the rate | the host | a streamed output vector; the client overwrites its own |
| the ping | the presser's machine; its verdict the host | 10 Hz visual progress snapshots relayed by the host; observers keep the run flag clear |
| the desk's short circuit | the host | its edge to every client; a client's short is cancelled and asked of the host |
| the cursor | whoever moves it | a sixty-hertz stream |
| the desk's sounds | the presser | effect events at the audio seam |
| the sky-signal set, the catch, the dishes | the host | roller, the host's event, parked client sim |
| a virus signal's screens on the desk | the host | the desk widget's begin and end, run on each client's desk; an end that finds screens still to be shown waits for the last one (`coop/interactables/virus_screens`) |
| the deck list, the database | every peer's shadow | content-hashed appends and deletes; the host's order |
| playback | the presser; anyone may stop | edge events |
| the desk's save family: save, delete, the deck's drive and send, the refiner's upload, start and stop | the host | a client's press as an intent the host replays; its gloss, stat and sounds back to the presser |
| the refiner | the host; a completion's gloss and processed signal, the one whose start began it | the host's state stream |
| drives, racks, modules, the crate, the file buffer | the host, canonical | any peer's operations, the host's array back |
| the desk's back plates, a transformer station's door | the host | polled and sent on change; a client's change is an intent the host runs |
| a drive's recorded row | the host | sent at the drive's own `upd`; a client's new drive's first row, from the client that brought it |
| the eraser's delete | the host | a client's press as an intent; the host's press and wipe shown on every client's eraser |
| the tape accrual | each peer, host-adjusted | a one-hertz re-snap |
| the servers | the host | state driven into each box |
| a SAT console command that rests on the world | the host, on the terminal it keeps for that console, with or without anyone joined | the typed line up; each console's printed lines and busy state to every peer |
| the upgrade levels | the host | the struct on change and at a join; a client's purchase as an intent |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `DeviceClaim` | a client to the host; the host to all, or to one peer | a claim, a release, the busy table; the host's end request, its ended verdict and its refusal; a free of a class with a revision provider carries the board revision, and the host's announce of one (an op 0 with no holder) tells a joiner's lane |
| `DeskInput`, `DeskScanEvent`, `DeskState`, `DeskLogLine` | the presser, relayed | a field delta (a dial's stopped offset among them); a quick-scan; the desk scalars; a one-shot log line |
| `DeskSimPose` (stream), `DeskCursorPose` (stream) | the host to all; the mover to all | the simulation outputs; the cursor |
| `DeskSndFx` | the presser, relayed | an audio effect event |
| `SkySignalState`, `SkySignalCatch`, `DishAimState` | the host; the host; the occupant | the signal set; a catch; committed coordinates |
| `DeskPingVerdict` | the pinger to the host and the host to observers; host to pinger for verdict | visual progress snapshots; a ping's or cheat insta-catch's verdict and aim; a refusal or the pinger's find |
| `DishArm`, `DishSnapshot`, `DishCalib`, `DishPose` (stream) | the host; the host to a joiner; the host, to all, to an intent's author and to a joiner; the host | the download's arm and reset, with the host's decoded and polarity; every dish's pose for a joiner; the changed dishes' precision, the live dishes an intent named (to all once the host performed any of it, to its author alone when it performed none), and every dish's for a joiner; dish poses |
| `DishCalibIntent` | a client to the host | the dishes whose precision the client's player just set with the toolgun's calibration tool or the uncalibrator |
| `SavedSignalAppend`, `SavedSignalDelete`, `MeadowAppend`, `MeadowDelete`, `MeadowOrder` | any peer, relayed; order from the host | list rows by content hash; the database's order |
| `DeskVerb` | a client to the host; the host to that client | a desk press with what its button acts on as the client saw it; the verdict, and the profile stat of a decode its start began |
| `RequesterFeedback` | the host to the requester | the hint, glossary entry or 2D sound a verb the host ran for that client showed on the host, for its own machine to show (the desk's press today) |
| `KerfurCommandAnswer` | the host to the requester | the host's refusal of a kerfur command, with the reason as an enum, or its wait for a body of the sender; the client words it itself |
| `PlayDeckEvent`, `CompState`, `CompData` | the presser; the host | playback edges; the refiner's state, its completions and its loaded signal |
| `DriveSlotState` | any peer to the host; the host to every other client, a line it accepted; the host to the source, answering a line it refused | a slot's occupant, inserted or ejected |
| `RackState`, `FloppyBoxState` | any peer to the host; the host canonical | rack operations and arrays; the crate stack |
| `PhysModsState` | a client to the host; the host to all, and its answer to that client | an ask to plug a module prop or take a slot's module out; the module set; the answer |
| `CoverState`, `CoverIntent` | the host to all, a take-off's answer to its asker; a client to the host | the plates on and unbolted, a station's door; a client's unbolt, take-off, set-back or door press |
| `DrivePayload` | the host to all and to a joiner; a client to the host; the host to that client | a drive's row; a client's own new drive's row; the host's own row, answering a client row it refused |
| `EraserPressIntent` | a client to the host; the host to all, or to a presser | the eraser's delete, with the drive the presser saw seated; what the host's eraser did, for each client's eraser to show; a press the host refused |
| `ReelSlot`, `ReelPose` (stream), `ReelEjectIntent` | the presser; the host; a client | slot edges; the corrector; a reel birth |
| `LaptopPowerState`, `LaptopPowerIntent` | the host to all and to a joiner, an answer to its asker alone; a client to the host | the computer's power level; a client's press of its power button |
| `PortablePcLidState` | a client to the host; the host to every client | a portable PC's lid, by its element id |
| `LaptopQuad` | the presser and the host | the file buffer, with the slot's generation |
| `ServerState` | the host to all | the servers' broken set |
| `SatConsole` | a client to the host; the host to every client | a typed line with its terminal's context; each console's printed lines and busy state, and to a typist alone the answer to a line refused |
| `DeskShortState`, `DeskShortRequest` | the host to all; a client to the host | the desk shorted (`on` 1); the host's answer to a refused ask, to its sender alone (`on` 0) |

## Late join

The occupancy table, the sky-signal set, the desk scalars, the simulation vector, the dish snapshot
and an armed download's arm are sent at the joiner's ready edge, after the desk rows so a dependency
is never applied before its base, and a reset the host made since the joiner's world was captured
goes ahead of them all, the game's own order of a reset, a catch and an arm; the deck list, the
database and the emails are seeded as deltas against the blob instant; every drive slot, every drive
row that differs from its class default (a row that arrives before its drive waits for it through
the join), the rack, the module set, the reel slots, the laptop's power, its slot (before its file buffer) and the crate
arrive as canonical rows from the host, and so do the refiner's state and loaded signal, while the
joiner's own restore of a saved decode is refused; the desk's two loops are re-sent from component
truth; a short circuit under way on the host's desk is sent again, and the joiner's desk shorts from the start.
A joiner never sees a running ping's stage visuals, only its outcome. A joiner gets every SAT console's printed lines and busy state at its world-ready; a
console's command runs on whoever leaves, the last client included, and only the end of the
host's session discards every console's terminal, its command stopping there. An eraser press's
show lasts its 3 s and is not replayed; its wipe arrives as the drive's row. A virus signal's
screens that still stand are begun at the joiner's ready edge, from their start, and their end waits
there for the last of them. The upgrade levels arrive with the save and never again.

## Known limits

| Limit | Evidence |
|---|---|
| The coordinate log's animated line families are generated per peer from inputs that never mirror, so the host's and a client's logs differ; only the eight one-shot lines ride the wire, the reset's line written by each peer's own reset | `[V]` `coop/interactables/console_state_sync` |
| A signal whose download's `begin` spawns a world prop (lifecrystal's crystal at the ROZ ship) spawns it on each peer, and a client's own is a world birth it does not author: the host's arriving birth adopts it when the arm's row came first, and it stays beside the host's when the host sent its birth before the arm's row (both ride the Default lane, so they arrive in send order) | `[RD]` `objectRenderer.begin`'s fourth step; the arriving birth's same-class match within 30 cm (`coop/props/remote_prop_spawn`) |
| The signal camera's trigger runs on each peer, as its arm's `begin` does; the main map's one, the locker looker, watches that peer's own camera and ends that player's run alone, who in a session with others is revived ([players.md](players.md)) | `[RD]` `mainGamemode.deleteActiveSignal`, `objectRenderer.begin`, `trigger_lockerLooker`; by design until decided |
| The desk cursor has degraded to a few frames per second mid-session; two mechanisms were removed, and a warning names an occupancy flap if it recurs | `[?]` `coop/interactables/desk_cursor_sync`; not reproduced since |
| A level-3 refiner completion's world trigger (the evil's spawn, the rozship's, the deer's) runs on the host alone; a client sees what that object's own lane carries (the rozship's: `coop/world/story_trigger_sync`) | `[V]` `coop/interactables/comp_sync`: the host is the one simulator; `[?]` each object's lane |
| The red phone's ring is per-peer randomness with no lane | `[V]` no lane exists |
| A client's own write to a drive whose row is still its class default is neither put back nor sent; no client-side writer of such a drive exists in the game (every writer is a verb the host runs, or a drive the client brings in) | `[RD]` the writer census of `prop_drive_C.data_0`; `coop/interactables/drive_payload_sync` |
| A SAT console command that spawns or destroys a class no lane carries (the rufus, the thiccfus and the llama's soul) acts in the host's world only; its typist does not see it | `[V]` no lane exists for those classes |
| A client's cheat menu (`uncalib`, `summonvirus`) and a virus its own save starts change only its copy of the dishes' precision, and the copy is put back at its next poll; the screens of such a virus stay on that client | `[V]` `coop/interactables/dish_calib_sync`; `coop/interactables/virus_screens` sends from a host alone |
| The fakeGrays event's level trigger (`trigger_fakeLmaos`) breaks its dish's server and zeroes the dish on the machine where an allowed actor enters its volume; on a client the zero is put back and the break stays that client's | `[V]` the chain: the eventer's fakeGrays event arms the volume, whose first object is the trigger; `[?]` whether a client's body on the host's copy fires it (the drill `coop/dev/gray_box_drill` walks a client into the armed box and judges it) |

## Code map

| Concept | Files |
|---|---|
| occupancy | `coop/interactables/device_occupancy` |
| the desk | `coop/interactables/desk_input_sync`, `coop/interactables/desk_sim_sync`, `coop/interactables/desk_ping_sync`, `coop/interactables/desk_cursor_sync`, `coop/interactables/desk_snd_fx`, `coop/interactables/console_state_sync`, `coop/interactables/virus_screens`; the dial drill `coop/dev/desk_dial_drill` |
| signals, the catch, the dishes | `coop/interactables/signal_sync`, `coop/interactables/signal_wire`, `coop/interactables/signal_catch_sync`, `coop/interactables/dish_sync`, `coop/interactables/dish_calib_sync`, `coop/interactables/download_arm_sync` |
| the deck and the refiner | `coop/interactables/deck_play_sync`, `coop/interactables/comp_sync` |
| drives, racks, modules, tapes | `coop/interactables/drive_sync`, `coop/interactables/drive_payload_sync`, `coop/interactables/eraser_press_intent`, `coop/interactables/drive_rack_sync`, `coop/interactables/physmods_sync`, `coop/interactables/physmods_ask`, `coop/interactables/physmods_judge`, `coop/interactables/tape_caddy_sync` |
| the laptop, the crate, the database, the servers | `coop/interactables/laptop_power`, `coop/interactables/laptop_power_intent`, `coop/interactables/portable_pc_lid`, `coop/interactables/floppy_slot_sync`, `coop/interactables/laptop_buffer_sync`, `coop/interactables/floppybox_sync`, `coop/interactables/meadow_db_sync`, `coop/interactables/serverbox_sync` |
| the SAT console | `coop/interactables/sat_console_sync`, `coop/interactables/sat_console_table` |
| the engine wrappers | `ue_wrap/desk/` (the dish, the console, the coordinate panel, the refiner pane, the drive chain, the tape caddy, the modules, the saved signals, the database, the audio, the SAT console) |
| the join seeds | `coop/session/join_seed` |
| tests and instruments | `coop/dev/drive_selftest`, `coop/dev/drive_drill`, `coop/dev/download_drill`, `coop/dev/desk_diag`, `coop/dev/sat_console_drill`, `coop/dev/calib_drill`, `coop/dev/desk_ping_drill`, `coop/dev/virus_drill`, `harness/autotest/autotest_seeddrill.cpp`, `harness/autotest/autotest_driveslot.cpp` (a drive taken out on one peer is out and carried on the other) |
| the desk's short circuit | `coop/interactables/desk_short_sync`, `ue_wrap/desk/desk_short` |
| the desk's back plates and the stations' doors | `coop/world/cover_sync`; `harness/autotest/autotest_cover` |
