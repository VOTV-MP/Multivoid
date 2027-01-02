# How each entity gets its identity, its expression and its destroy

The map of every synced entity family: where its birth is caught, what names it across peers, who
owns that name, and how its destruction propagates. This is the question "which seam expresses
this thing?" answered once. Companion: [coop-dispatch-visibility.md](coop-dispatch-visibility.md).
Evidence tags: `[V]` verified from code or a run, `[RD]` from a comment or a reverse-engineering record, `[?]` needs a probe.

## Identity ranges

The element registry (`coop/element/registry`) splits one id space in two: the host allocates
from the lower half and each client from the upper half for the elements it creates locally, and
two trust gates check which range a sender may have allocated from. Every wire receiver is
host-authoritative except the kinds either range may send, a destroy and a convert. `[V]`

**No passive mint.** A client's census walk tracks a keyed prop by its key but mints no element: keyed identity is host-authored by construction, a save-loaded prop adopts the host's id by key, and a client-born prop is minted at its express seam, which broadcasts in the same breath. A passive census mint once produced about two thousand zombie double rows per join. The one bind owner (`coop/element/identity_create`) carries the guards: the host rejects a wire row over a live host-local actor, a client dissolves its provisional row on the host's word, and one actor is one row. On the host, a peer's spawn resolving onto a host-authoritative actor is handed back: the actor is enrolled if untracked and re-expressed under the host's id. `[V]` The keyless trash lineage (a chip pile, a garbage clump) is the same: a client mints no id for its own loaded native, which binds the host's id directly, and the join sweep finds the unbound ones by its own walk. `[?]`

**A key on the wire resolves through `coop/props/prop_key_index`**, which holds every live keyed prop
of the current world: membership from the engine's own birth and death notifications, the key from
the four bodies that write it (`init`, `loadData`, the `setKey` event, and a `getKey` after another
object wrote the key). A wire read that misses first catches the object index up, so its miss means
no such prop here; a read that cannot answer yet (no session seed, no current world, a birth still
loading) says so instead, and the host's uniqueness check at enrolment reads the index as it stands. The tracked set the census keeps by key is a different thing, what this peer has
enrolled or tracked, and only the join sweep and the save-transfer key diff count it. `[V]`

**Tracking is gated on hosting, never on a peer being connected.** Every catch and enrol below runs whenever a session exists with the host role: an event actor spawned while the host is alone must still enrol, or the connect snapshot has nothing to send when someone joins. Only wire sends are peer-gated. `[V]`

## The families at a glance

| Family | Birth dispatch | Caught by | Identity |
|---|---|---|---|
| keyed props | the save; a spawner; the spawn menu; a container extract | the object scan at world start; the initialisation post observer; the finish-spawning seam | the save key, plus a host id |
| chip piles | the save; a re-pile | the object scan's keyless lane; the native seam on the re-pile spawn | a host id only, keyless |
| the unrolled sleeping bag (`sleepingbagWrap_C`) | the packed bag's unroll, inside its Blueprint (host-run for a client's press, `sleepingbag_sync`) | the finish-spawning seam on the host | a portable random key minted at its host birth (the game never keys it: its construction runs `gen(false)`, never `init()`), plus a host id; a wrap already in the host's world before a client connects: unmeasured |
| a bed event, a treehouse sleep and a dreamer (`bedEvent_C`, `event_arirTreehouseSleep_C`, `dreamer_C`, `dreamer_dreambase_C`) | the eventer; the save's replay (`actor_save_C`) | the host's only: a client's birth of one is refused at `BeginDeferredActorSpawnFromClass` from any source, the replay included (`shared_births`) `[?]` | none crosses: no copy stands on a client; the first dreamer is told as a state (`DreamerState`), the wake events run on the host for the one who woke (`sleep_events`) |
| a notebook's page text | the editor's commit and close (`ui_notebook`), a torn page added (`playerUsedOn`) | the prop record lane (`prop_save_data`): the editing peer publishes the notebook's own record | the notebook's save key; one editor at a time through a `device_occupancy` claim keyed by that key (`note_<hash>`); the host takes a record from the claim's holder or, while free, from anyone |
| a drawable paper's drawing (`prop_paper_drawable_C`: the pixels of its render target `rt`) | the close of its screen, `ui_paperDraw_C::quit`, and the forced exits of that screen (the host's end request, a fall) | the object-content lane, kind 2: the watch reads `rt` at the close, a client sends it, the host judges and applies it and fans out its own re-encode | the paper's prop key (the wire key is its hash, `draw_<hash>`); one drawer at a time through the claim, which the paper lane keeps past the screen until the picture's end; the host numbers the revision; mid-join: a joiner's world holds the drawings as the host saved them, later drawings reach it as owed pictures `[?]` |
| the bay window's grime (`d_window_C`, one in the world: the pixels of its render target `rt_w`) | the window's own 120 s timer (`dirtify` to `dirty`, a splotch) and a sponge's dab (`cleanPhys`, `cleanAtPoint`), all one `UCanvas::K2_DrawMaterial` | a pre hook on that native, gated first on the calling frame's class: on the host it numbers each draw (`window_draw_stream`, `WindowDraw`); on a client it cancels every draw but the dab of a sponge that client's physics owns, and a script-gate watch cancels `dirtify`; the picture is the object-content lane's kind 3 | no key of the game's: the hash of the window's portable identity; the host numbers the draws (`seq`); a client's own dab goes to the host as `WindowStroke` and returns as a `WindowDraw` carrying its origin slot and count; mid-join: a joiner is sent the picture at its world-ready edge, holds the stream's draws until it lands and draws those after its seq; a gap asks for it again (`WindowWant`) `[?]` |
| a grime decal (`grime_C` and its subclasses: the save's wall, floor and ceiling dirt, a spill, blood, a poo splat, a fallen leaf, a crack) | the save's load; a spill word's birth (`spill_sync`), a fallen leaf, a body's or a monster's blood | the scan hub's grime pass (`grime_sync`) hands the host each decal it first finds, and the host mints its element there, at a spill birth's `Broadcast` and at `IndexNow` for a leaf; the destroy is the death seam's end of play (`ElementType::Decal`) | a host element id per decal (`grime_decal_host`), told to each client in a `DecalBind` and bound there by class hash, the location's float bits and, for twins at one place, the orientation (`grime_decal_client`); expression: a `GrimeChange` names the id and its generation (fall, answer, end), a client's own stroke is an ask the host judges (`grime_judge`), and a decal that ends is `kEnd` to the slots holding its bind `[?]` |
| the trash clump | the grab, inside the Blueprint; a broom stroke; an event's rain and a few creatures' graphs | the native seam on the clump's deferred spawn -- a broom's reads the swept pile out of the broom's frame; one born of no pile is taken at its finish by the watcher's clump family (`coop/props/clump_birth`), and its drain mints the id and sends the `PropSpawn` in the birth frame (piles.md, Known limits) | the same host id rebound at birth, or a host id minted in the birth frame; expression: `PropSpawn`, then the roll lane (`coop/props/trash_roll`); destroy: `ToPile` / `PropDestroy` `[?]` |
| a held physics prop | the grab | the new-held edge of the local stream | the key it already had; a keyless one is minted a key at the edge |
| the hotbar hand item | the hotbar switch | not a world entity: polled as player state | none; display only |
| a pocket pickup and a place | the destroy seam; the finish-spawning seam | the drop-intent door | the parked key |
| a guest putting on a backpack | `prop_backpack_C.equip`, inside the Blueprint | the script-body gate on a guest: cancelled and asked of the host (the container act's Equip, `pack_handover`), whose destroy ends the prop | the prop's host id; the pack moves into the guest's stored profile, and the guest files it from the profile stream's news; mid-join: the ask waits for the asker's world `[?]` |
| characters | a deferred spawn | the native spawn catch, every birth on every route; the object scan | a host id |
| the wisp swarm | `EX_CallMath` spawns from the swarm trigger's graph | the native spawn catch, as every creature | a host id |
| the Geom Octa (`geomOcta_C`) | the host's night roll (an Octa, else a night egg); the Tools window's spawn button; the spawn menu's row | the native spawn catch on the host, as every creature | a host id (an NPC element) |
| the deer and the walking tree (`deer_C`, `walkingTree_C`) | the host's spawner tick, which rolls an absolute map point; a client's own tick is refused by `spawn_authority` | the host's spawn catch for the NPC lane; a tree's size and landing by `ambient_creature_sync`, read at the birth the object index announces and at the entry of `OnLanded`; a deer's dissolve is each viewer's, run by its mirror's own kept tick on a floor the pose drive refreshes `[?]`, its end the host's destroy | a host id (an NPC element); a mirror born after a tree's message is written again `[?]` |
| a dirt hole, a beehive branch and a murder kerfur's grave (`susDirtHole_C`, `beehiveBranch_C`, `murderKerfuroDig_C`) | a hexahive's tick, a sus hole's own tick on every peer (a client's hole is its player's roll: its birth is refused at `BeginDeferredActorSpawnFromClass`, sent as `SpawnerRollIntent`, and made by the host if its ring, grass and standing-hole checks pass: `spawner_roll_intent`), the beehive ticker's timer, the host's `kerfusPossessor_C` for a grave, or the save | the birth the object index announces and the death the death seam hears at end of play (`ambient_births`); a branch's key at its own `getBee` and `loadData`, and every standing branch and picnic warp arrow at a joiner's census; sent by `ambient_fixture_sync`, a grave's step again after its `digOut`; a hole's end is each viewer's, so no end of one crosses | a hole: a host id, placed, and at a join the host's living holes; a branch: the key its nest was born with, kept after a player takes the nest, and bound to the joiner's loaded branch of that key; a join ends the loaded branches the host's census-end does not name `[?]`; a grave: a host id, bound to the loaded grave at that place, its step the host's, a client's copy digging nothing and bearing nothing (`coop/world/murderfur_grave`, `shared_births`), its shovel or rake asking the host to dig (`coop/props/scoop`) `[?]` |
| a buried-item mound (`dirthole_item_C`, `dirthole_item_3am_C` and `dirthole_item_goreSlither_C`, each an `actor_save_C`) | the save (every mound is in the gamemode's `allDirtholeItems`, its own BeginPlay's Add); the timer of `undergroundGarbageSpawner_C`; a player's burying of a held prop in a hole (a mound with `grab` set, holding the prop) | on the host the watcher's second family (`bury_host.cpp:515`, `RegisterFamily`): `OnBirth` queues and `OnDrain` meets and tells (`bury_host.cpp:312`, `:319`); at a joiner's ready edge `OnResetEdge` reads the gamemode's mound list (`bury_host.cpp:536`, `:546`, called from `connect_replay.cpp:289`); a client's own mint is refused at the script gate once its world is announced: the mounds' BeginPlay (its actor destroyed at the next tick), their `ReceiveTick`, the goreSlither mound's `ReceiveTick` and the spawner's `timer` (`bury_choke.cpp:66-95`, `:180-190`) | a lane-local u32 per mound, minted at the host's first meeting of it and never reused in a session (`bury_host.cpp:159`); no element id, though a grab mound's row carries the buried prop's eid; expression: `BuryState` (381) rows of id, class, place, yaw, time, age, name and flags, 100 a tick per joiner (`bury_host.cpp:46`, `:446`); a client binds a row to its save-loaded copy at the exact place bits, else at the drain-done to the nearest unbound copy of the row's class within 2 cm whose grab and name match, else spawns it inside the apply latch (`bury_client.cpp:203`, `:230`, `:328`); a grab mound waits for its prop's copy and the game's own `buryItem` buries it once the mirror layer shows the copy (`bury_client.cpp:260-273`, `:278-288`); destroy: the host's end of play sends `MoundGone` (a level stream-out is counted as an end, unmeasured `[?]`), and a `pullOut` that held a prop sends `MoundPulled`, replayed on the copy as `pullOut`, `setPropProps(false x4)`, `digUp` (`bury_host.cpp:336`, `:372-403`; `bury_client.cpp:373-385`, `:389-412`); the drain-done sweeps the joiner's own copies no row named, 100 a tick, unless more than half of them would go (`bury_client.cpp:421-435`, `:496-500`) `[V]` (the bury drill's arms `mound_cross`, `sweep`, `join`, `pulled`, each with its red) |
| a hole (`dirthole_C`, which the shovel's dig, a zombie, a funguy and a goreSlither's landing make, and its subclass `dirthole_rake_C`, the rake's dig; an actor, never saved, with a 300 s life) | a player's dig notify on its own game; the game's other makers, on the host; the hole's own BeginPlay IS its reveal (loot by the mound it overlaps) | on the host a POST on the hole's `ReceiveBeginPlay` names and tells it, and one walk of the holes that stood before the watch was live adopts them (`bury_hole_host.cpp:200`, `:211`, `:310`); a `susDirtHole_C`'s child is the fixture lane's and is not told (`bury_hole_host.cpp:166-172`); on a client a PRE on the same body cancels the reveal in every case, keeps a lane copy (the apply latch) and a child, and for a hole of its own reads it for the ask and destroys it at the next tick (`bury_hole_choke.cpp:68-93`, `:126-132`) | a lane-local u32 per hole, minted at the host's meeting and never reused (`bury_hole_host.cpp:192`), a space of its own beside the mounds' (the op tells them apart); a client's dig is an ask (`BuryAsk` 382, op Dig: class, matType, place, request id) judged in this order: the hand held the tool within `kHandLagMs`, the place is within 500 cm of the sender's puppet, 300 ms since its last grant, under 64 living holes, the ground the dig takes within 50 cm of the place (`bury_dig_host.cpp:139-155`); a grant makes the hole on the host from its own trace and the puppet's forward, and no answer is sent (`bury_dig_host.cpp:213-248`); a refusal answers `BuryAnswer` (383) with a reason the client shows as fixed text (`bury_dig_host.cpp:84-102`, `bury_dig_client.cpp:133-148`); the host's hole reaches every client as `HoleBorn` (id, class, matType, place, rotation, scale, age: `bury_hole_host.cpp:115-136`), spawned there inside the apply latch with its BeginPlay cancelled and the life of 300 s less the age (`bury_hole_client.cpp:58-99`); a joiner is sent them after its mounds' drain-done (`bury_hole_host.cpp:341-352`); a client's use of a hole with its held item is an ask too (`BuryAsk` op Use, the item's record as `BuryCarry` 384 chunks): its `playerUsedOn` on a copy is cancelled (`bury_use_client.cpp:169-184`), and the host runs the hole's own verb with a copy of the item in the sender's puppet's hand (`bury_use_host.cpp:256-272`, `hand_carry.cpp:103-178`), refusing an erie plush (`bury_use_host.cpp:178-184`; a farm plant's seed plants the hole) and answering `Consumed`, on which the client destroys the item it pledged (`bury_use_client.cpp:302-318`, `hand_carry.cpp:62-78`); destroy: the host's end of play sends `HoleGone` (`bury_hole_host.cpp:240-254`), and a copy also ends by its own life span `[V]` (the bury drill's arms `dig_reveal`, `join` with its red `bury_hole_drain_off`, `bury_arm`; the hostile drill's `bury_dig` and `bury_use`) |
| the shovel's thrown dirt (`prop_dirtball_C`, a garbage clump subclass) | `mainPlayer_C::throwShovelItem`, called from the dig montage's notify while the shovel component (`wSubmesh`) holds the dirtball mesh, which a granted dig loads (`shovel_dirt.cpp:30-39`) | on the host the game's own throw runs and the ball is a clump of no pile, taken at its finish by the clump family (`clump_birth.cpp:75-108`); a client's `throwShovelItem` is cancelled at its PRE for its own player with dirt on the shovel and asked of the host (`bury_throw_client.cpp:92-125`); the host spawns the ball by the game's three steps (`shovel_dirt.cpp:41-52`, `bury_throw_host.cpp:121-124`) | the host element id `clump_birth` mints at the ball's next drain, with its `PropSpawn` in the same frame (`clump_birth.cpp:110-143`); no bury id; the ask (`BuryAsk` op Throw: the spawn place and rotation and the velocity the game computed) is judged by the hand holding the shovel, the host's word of dirt (a granted shovel dig since the last throw, spent by the ask itself) and the place within 300 cm of the puppet (`bury_throw_host.cpp:107-116`, `bury_dig_host.cpp:161-166`, `:244`); expression: the roll lane (`coop/props/trash_roll`); destroy: the ball ends a hole it overlaps by the host's own physics, the hole's box-overlap body running natively on the host and cancelled on a client's copy (`bury_use_client.cpp:186-194`), as a `PropDestroy` and a `HoleGone`, or it lands as a chip pile, which the trash seam sends as a `PropConvert` onto the ball's id (`bury_throw_host.cpp:136-138`) `[V]` (the bury drill's arms `shovel_fill`, `swing_pile`, `pile_fill`, with the red `bury_throw_ask_off`) |
| a prop's fire (the Fire aspect, state kind 10: one `burning` byte) | a flammable's `ignite_s` on the host, where a client's light is asked (`prop_act_fire_ask`: a held igniting tool's, or a party demon's own hit, verb 2, since its `addDamage` calls its `ignite`); a torch's `burning` is its own, so its `upd`; a prop that burns before its element exists is told at its birth; a joiner's snapshot (`allBurningObjects`, and the lit torches among the Prop elements) | POSTs on `comp_flammable_C` `ignite_s` and `extinguish` and `prop_torch_C` `upd`, the host's prop-birth subscription (`prop_act_fire`, `prop_act_fire_state`) | the prop's own eid; a Prop element only (a peer's copy of one runs none of its own fire; an NPC, a kerfur, a building, a decal, the toilet, the chip pile, eriePlush and a player keep their local fire, a named gap) `[?]` |
| a ground fire (`fire_C`) | a bomb bottle's break, a lit cigarette in a bed; its own BeginPlay lights it | the world-actor lane's spawn catch on the host, with a birth tail (box extent, fire size, effect rate: `world_actor_fire`) set on the copy between its begin and its finish | a host id (a WorldActor element); the host's destroy at burn-out ends the copy `[?]` |
| event actors | a deferred spawn, or a graph spawn | the native seam: the creatures' birth rule, over a second, disjoint class list | a host id |
| the walking pyramid (`piramid2_C`) | the pyramid spawner's deferred spawn on the host; a client's mirror is born from the wire | the native seam (`npc_world_enum`, then `HostEnroll`); the mirror's materialisation gives its actor tick back (`piramid_sync::OnMirrorMaterialized`), since the generic park would stop the beams, the look-at and the hover | a host id; expression is the pose stream, with the heading, the head's look target and the chased wisp as auxiliary fields; its four brain bodies (`seeWisps`, `checkIfReached`, `randLoc`, `changeLook`) are refused on a client by name watches at the script-body gate, resolved when the class loads; the gather is sent from the host's watch on the wisp's own `gather` (`PyramidGather`: the wisp is the instance, the pyramid its `piram2` argument) and applied on the client from the host's verdict by entering the mirror's event graph at the game's own gather commit (`ExecuteUbergraph_piramid2`, entry 6733, past the reached-check's distance test), with no replay and no wait on the distance, a gather whose mirror's bind is deferred waiting in `bind_wait`; a joiner mid-gather is sent the live one and applies it through the same entry; destroy by the world-actor lane, the wisp's by the creature lane `[?]` until `coop/dev/pyramid_drill` runs |
| the garage Soltomia (`soltomiaCleaning_C`) | the host's `soltoClean` event spawns it hidden; its box run shows it; the garage door's `opened`, while it is active, plays its montage, whose end destroys it | the script gate's watches on its box, its `opened` and its `ReceiveDestroyed` send EventCue 111 and 110 once per Soltomia, 112 per opening and 131 at its end, and a joiner's ready edge reads the actor fresh (`soltomia_sync::SendJoin`); a client's copy is a deferred spawn let through the world-actor lane for this lane alone, its begin play, box and end refused, destroyed by 131 or its own montage | the host's actor; a client's copy is its expression by cue, and the cue carries no id, so one Soltomia is mirrored (the first active one) `[?]` |
| the kerfur | conversion verbs inside the Blueprint (two boxes turn on inside their own `actionOptionIndex`) | the script-body gate on the verbs: refused on a client, converged at the return on the host; whom it serves, its player-0 reads answered on the host with the puppet of the client whose command it runs (`kerfur_command`, `served_player`) | one host kerfur id across both forms; rides: the ATV's stamp names it (riderEid) and `npc_ride` seats the mirror by its own `sitOnCar` `[?]`; what an Omega holds: the host's prop, named by its element id in a look, a copy's hand holding its mirror of it (`kerfur_held`) `[?]`, a guest's give and take-back being the host's take and drop (`kerfur_command_take`) `[?]` |
| the colour of a coloured kerfur box and of the coloured Kerfus (`prop_kerfurOmega_col_C`, `p_kerfus_col_C`, their `hsv`) | the host's apply of the colour picker; a guest's pick is asked of it (prop_act family KerfurColour 44) | the script-body gate on `intComs_applyColor` (`coop/props/prop_act_kerfur_colour`); at a birth and in a joiner's snapshot the state engine tells it, and the box's save record carries the field too, the Kerfus' does not | the box's prop eid; state kind 22, the three floats of `hsv`; each peer's copy paints itself by its own `setColor`, the Kerfus by its `upd` `[V]` (`kerfur_colour_drill`) |
| the Omega's outfit and pat (`drip`, the pat montage) | a player's `equipItem` or `unequipItem` and the equipment screen, a load of the save, inside the Omega's Blueprint; the pat's `actionName` branch | the script-body gate: `updateDrip`'s POST on the host (every writer of `drip` ends in it), `playerUsedOn` and `upgradeTake` PREs on a client (cancelled and asked of the host as `prop_act` families), `actionName`'s PRE and POST for the pat | the Omega's NPC element id; the outfit is the host's rows, sent whole by `KerfurDressState` at each `updateDrip` and to a joiner (none at a registration: no game route dresses an Omega before it registers); a client's copy not bound yet holds the word until `npc_mirror` / `npc_adoption` bind it; a pat is the same word with a flag `[?]` |
| the plain kerfur (the Kerfus) | a keyed prop with a brain; on and off are a field, not a second form | the prop lanes for identity and the record at birth; while on, the host's prop drive for its pose; KerfusState for on, charging and energy; whom it follows, its player-0 reads answered on the host with the puppet of the client that turned it on (`kerfus_follow`, `served_player`). The murder kerfur (`murderKerfur_C`) is another prop with a brain: the prop lanes for identity and birth, the host's drive stream after each tick (`murderfur_host`), a client's copy with its brain off (`family_prop`, its row in `npc_mirror_families`), its event count, shows and looks on the creature lanes at its spawn and to a joiner, a client's swing or shot a `HitIntent`, its hit on a guest a `PlayerHit`; the grave it is buried in is a fixture (`ambient_fixture_sync`, above) `[V]` | its prop key and host eid; the murder kerfur's copy is a prop mirror marked as a creature mirror |
| the walking mannequin (`prop_wMannequin_C`) | the host's `ticker_mannequinSpawner_C` tick (a client's is refused by `spawn_authority`); it is a keyed prop with a Blueprint brain | the prop lanes for identity; at the host's mint of its eid `walker_target` claims it into the drive stream (the subscriber on the prop lane's mint, drained on the game thread), so its copies move by `PropDrivePose`; a client's copy runs no brain (`walker_brain`) `[?]` | its prop key and host eid; the copy is a prop mirror moved by the drive stream, not a second walker `[?]`; on the host `walker_target` holds a TARGET slot per claimed walker (0 the host, none 0xFF), set at the walker's pinned `GetPlayerCameraManager` calls by a post hook that answers a client's target with its puppet's body, and KEPT until lost: its slot left, its puppet not alive or bodiless when read, or beyond the Blueprint's own 20000 uu range `[?]`; the walker's `looking` and that slot cross as `WalkerState` (host to all, at the claim, on each edge of either, and to a joiner at its ready edge; the `looking` edge is a post hook on `SetAngularDamping` that acts only at the walker graph's pinned calls), and a client's copy takes `looking` as its `anim.stand`, holding a state for a copy not born yet until the prop lane binds it (`walker_state_host`, `walker_state_client`) `[?]`; its freeze is ANY living player's gaze: each client judges every walker copy it has and sends the level as `WalkerSeen`, the host keeps one bit per held walker and client, and answers the walker's own `isBoxInFrustum` and `WasRecentlyRendered` reads, at the walker graph's pinned calls, true while a client that is alive and within 30000 uu says "seen" (otherwise the host's own camera answers), so the walker's own `saw` timer releases it (`walker_gaze_host`, `walker_gaze`) `[?]` |
| a deployed hook or rope | the fire input, inside the Blueprint | the thrower polls its own `activeHook` field | `(owner slot, sequence)` while the thrower holds it, a host-minted save key once anchored |
| a laid garden hose (`groundHose_C`, an `actor_save_C`) | a hose coil used on a faucet, inside its Blueprint (the hose follows its player's walk until the coil finishes it); the save; a client's route, which the host lays | the script gate's POST watches on the hose's `finish`, `detachSprinkler` and `gen` (the faucet's pickup), read at the next drain, and the engine's end of play for its destroy (`coop/world/ground_hose_sync`); a hose being laid is sent by no one | its save key (a hose a client laid is laid by the host under the key the client sent). Expression: the HOST's record (the points, the faucet's key, the sprinkler's key) laid on each peer by `loadData` and `finish`, tied to that peer's faucet and sprinkler of those keys, so the faucet's shared water runs the sprinkler there too; a state whose end is not bound yet waits for it. Destroy: the host's Gone (`GroundHoseState`), a client's take-up reaching the host first as a `GroundHoseIntent` removal. Mid-join: the joiner-only set at its ready edge (`QueueConnectBroadcastForSlot`), the host's truth for each key, a gone for each key of the standing hoses kept at its save cut (`CaptureJoinKeys`) that no hose holds now; a broadcast with no world-ready client sends none. `[V]` the code; the drill's arms (`autotest_ground_hose`) `[?]` until their rig proof |
| a hung string of lights (`xmaslight_C`, an `actor_save_C`) | the item `prop_xmaslights_C` in a player's hand, inside its Blueprint (the first click spawns the string, the right button ends it); the save | a script-gate post on the string's `finish`, and the engine's end of play for its destroy (`coop/world/light_string_sync`); a string being hung is sent by no one | its save key, which the host gives at its own player's finish; a guest's string keeps the key the guest asks with, and the host refuses a key another thing holds. Expression: the points and `noLight`, built on each peer by the game's `addLight` and `finish`; a guest asks to hang one (`LightStringAsk`) and the host judges it and builds its own. Destroy: the host's gone (`LightString`); a guest's take is cancelled on its own copy and asked of the host. Mid-join: the whole set at the joiner's ready edge, which also drops the save's strings the set does not name. `[V]` with one guest (`light_string_drill`) |
| an explosion (`explosion_C`) | a Blueprint's deferred spawn (a projectile, a fuse, a burn, a broken prop, a device) | on the host the capture watch on its begin-play; on a client the deferred-spawn post, which dissolves it after the request half has read its source | none: the host's actor is the only one and each client spawns a copy of its own from `ExplosionSpawn` |
| a remote player's puppet (`mainPlayer_C`, unpossessed) | `RemotePlayer::Spawn` -> `engine::SpawnActor` | registered between its deferred spawn and its `FinishSpawning`, by the before-finish callback; unregistered after its destroy (`DestroySlot`) | the peer's slot in `players::Registry`; expression: its hidden flag (`bHidden`) has one owner, `coop/player/puppet_hide`, a bit set of reasons per slot (a nightmare, from `sleep_sync`'s rest state; a visited map, from the visit record) that hides the copy while any is set. The visit reason is read from the pose: a pose below `level_visit::kVisitFloorZ` is a player in a map visited below the world, recorded by a pose listener on every fresh pose and applied by `level_visit::Tick`, so a joiner's first pose of a visitor, a respawned copy and a lost packet need no snapshot of their own (MTA keeps interior and dimension as a reliable state with a join snapshot; here the place is part of the pose). The slot's reasons end with its departure and the session's end; a puppet is a physical body: its capsule keeps the engine's query-and-physics default, because a prop that leans on a player rests on that player's real capsule on the player's own peer, and its copy on the other peer needs the puppet's capsule as the same support (measured on the body-push drill: a leaning woodchipper's copy held within 0.10 cm on a physical puppet and fell 12 cm on a query-only one; a WorldDynamic overlap was refused too, since seventeen NPC capsules and the kerfur share that type) `[?]` |
| a fallen peer's body (the puppet's own `Mesh`, or `playerRagdoll_C` under the host's `world.ragdoll_plush`) | the wire bit's rising edge arms it, the first ragdoll pose after it completes it (`PeerRagdoll`, a per-viewer display; never a world entity, nothing is spawned under a body) | the `Mesh` simulates on the pinned, in-memory-patched `kerfurOmegaV1_Physics` (`peer_ragdoll_asset`), detached from the capsule, pulled toward the streamed pelvis; the plush is spawned at that pelvis | the puppet's slot: no id of its own. Identity: `RemotePlayer::OwnsBody` matches the `Mesh` under a body and the plush actor under the plush, the style chosen once at the edge and held to the fall's end; the bit's falling edge re-attaches the `Mesh` (saved relative transform, collision, override asset) or destroys the plush `[?]` |
| a rider on a registered mover (today the cargo lift's platform, the `prop_cargolift_C` child of `cargoLift_C`) | none: the rider's own engine names the base it stands on (`BasedMovement.MovementBase`) | `coop/player/pose_bases`: the sender maps the child platform to its parent lift, the receiver resolves the hash through its own map | the lift's portable interactable key hashed to 32 bits in the pose (`baseId`), with the offset from the platform's location (`bx, by, bz`); a base that is no registered row is sent as none. Expression: the puppet's root is attached to the platform while its pose names a base that resolves and passes the host's axis check (`remote_player_based`), so the engine carries it; otherwise the absolute pose places it. A ragdolled or seated body never rides. A joiner needs no state (the pose is a stream); a base its index does not hold yet is placed by the absolute pose until it resolves. The offset is in world axes, so a mover that rotates is a row of its own `[?]` |
| an ATV (`ATV_C` and its descendants, the witch car included) | the save; a runtime spawn | the object scan's ATV lane (`atv_index`); the host announces each by key (`AtvSpawn`); the seat and the syncer are the host's table (`atv_authority`) | the game's own key, which the save carries; a runtime one gets a synthetic key at its host birth |
| status effects (effect_C) | each peer's own, from its gamemode's addEffect; never sent | -- | none: a per-process actor; at a join the host's effect records are reset out of the joiner's save at the join |
| a fuse tower (the three `coordRadarDish_C` and the one `radiotower_C`) | placed in the level; no runtime birth (the gamemode's `radiotower` is its one `GetActorOfClass`) | not caught: the host reads each tower every tick; a client keeps the host's last row of each tower and applies it when the tower resolves (the dish by the object index, the radio tower by the gamemode's field), looking up again once a second while a row waits | the pair (kind, id): a dish's own `id` 0..2, the radio tower's 0; its state, not its life, is what crosses (`coop/world/fuse_tower_rows`) |
| a plant (`growingPlant_C` and every class under it: a planted seed, the winter bush, the mushrooms, the herb, the pine) | the save; a pot or a seed; the winter bush ticker and the spores, the church's herb roll | not caught at birth: the host's poll lists every plant by the object index's class set; a client's spawners are refused at the script gate | its save key (minted by its own `getKey` when it has none); the class travels with it |
| the building pieces (`nail_C`, `customWall_C`, `customWall_unfinished_C`, `poster_C`, `rug_C`, `candle_C` and their subclasses, all `actor_save_C`) | a player's build verbs, inside the Blueprint; the save; the level, which places one wall and five posters | the spawn watcher's finish seam hands the actor to `building_birth` before its prop filter drops it (a wall, a poster, a rug, a candle or a nail); its drain runs after the tick's prop births, so a nail's end first expressed in that tick has its element id. The host walks the world for the pieces it already has at each joiner's connect replay and when its registry is re-seeded, and gives each without one a Building element row (`building_enrol`) | the save key, held in the key index's Building lane (read by `ResolveIn(Building, key)`; a prop read never meets a piece, and a uniqueness check counts both lanes), plus a host id on the row, which also keeps the key the piece was found with when the host re-keys a duplicate. Expression at a join: `BuildingSnapshot` names every piece the host holds (id, key, found-with key, class, place) and the joiner binds its own copy by key, then by the found-with key once the replay's end op has shown which keys the replay names itself, one id per actor, and of copies that share a key the one nearest the host's place (`building_adopt`); a copy the key index cannot answer for waits and is left, never destroyed. A piece the host lost between the joiner's capture and its ready edge is named gone by its key and the place it stood, from two walks of the host's world and never from rows, and the joiner destroys its copy with the nail's drop suppressed (`building_join`). A row ends with its actor, its world and its session, and ends no actor. After the join a wall, poster, rug or candle born, changed or destroyed on the host reaches every client as `BuildingState` ops (`building_birth`, `building_state`): a birth carries the id, key, class and record (so the client builds it at the record's transform, `building_apply`), a state the changed record and whether the wall was damaged since it loaded (the crack a damaged host shows is health/100, a load restores health/maxHealth), a destroy the id; the join sends a state after each piece. A client's own damage, brick overlap and buildWall, and a cheat wallfixer's loop, are cancelled at the script gate (`building_inert`); a player's act says one hint. The acts of its own tools are cancelled there and asked of the host: a wall, or a nail from the hand, the pin, the nailgun or the hammer (`build_place`), and a wallfixer's stroke or the builder's take-down of an unfinished wall (`wall_act`); the host makes or changes the piece, and the ops above tell it `[V]` (`build_place_drill`, a host and one guest). A guest's take-up of a laid rug or poster and its lay of a roll are cancelled there and run by the host (`roll_act`, the Piece and Roll verbs): the take-up is the piece's own action 7 by the guest's puppet, the lay spawns the roll's own `rugClass` or `posterClass` and ends the roll, so the birth and the destroy are the ones above `[V]` (`roll_drill`, two players and a rejoin). A candle goes the same way, laid where the guest looks with the model it chose; a flame on a guest's copy is refused, and the guest's own lighter is asked of the host by the candle's element id (`prop_act_fire_ask`), whose burn time the state op carries `[V]` (`roll_drill`, arm candle). A client's swing at a health wall or a nail is the exception: the hit lane claims it first (`hit_target_building`, the third target of `coop/player/hit_intent`), cancels the piece's `addDamage` and sends the piece's element id with the struck point; the host judges the swing (the held item, its reach, the facing and the sight, then the swing's own Visibility-channel line trace, which must strike this piece within 25 cm of the point, since a wide wall's origin can lie metres from it) and runs the piece's own `addDamage` with a null damager; a wall's health and crack reach every client by the state op `[?]`, and a nail ends as the destroy op with its drop a host prop `[?]` until the building state drill's `nail_hit` arms have run; a swing at a copy bound to no element is cancelled and counted. Mid-join: a joiner's copies are unbound until its replay binds them, and an unbound copy's swing is cancelled at the claim, said once per copy (a swing is an act, not a state: nothing is held for the joiner, whose next swing at a bound copy is judged). A nail is the same family, told by the same ops (`building_birth`, `building_state`) with a suffix after its record: the host element ids of its two ends and of what it is attached to (0: no element) and its transform relative to that. Identity is the key plus that suffix; expression is the record and the suffix, linked on a client by `building_nail`: the copy's two ends are waited on by event (`bind_wait`, one hold per end id, replayed by the end's bind), the game's `processKeys` resolves them to this client's mirrors, and the copy is attached at the host's relative transform at its `aea`. A prop that unbroken nails pin to the world, a wall or the ground (`building_nail::Pinned`: the nails led from it, through props nailed to props, to an end that is no prop) is no client's to carry or push: the host refuses its hold (`PropHoldRefused`, holder `kHoldRefusedPinned`) and its push claim (`PropSyncRefusal::Pinned`), and a client lets its own grab of one go (drill: the building state drill's n8, red `nail_guard_off`, the push claim; the hold refusal `[?]`). A client's nail between two props holds no PhysX constraint (the host's streams the pair); one pinned to the world keeps it. A client's nails are inert (`d1`, `d2`, `addDamage` cancelled; a swing's own `addDamage` is claimed first, as above). Destroy is the host's alone: the destroy op, applied with the nail's drop suppressed, so the host's drop (a prop with an element id) is the only one `[?]` |
| a custom picture on a piece (the host's own file shown by a frame `prop_picture_h/s/v/t_C`, a poster, a held poster, a held rug or a flag; the piece itself is a prop or a building element with its own row) | the host's paint (`setPoster`, `settex`, `setSkin`, `setTex`, `upd`, the picker apply), its `importAssets` refresh; a client's pick is asked of the host (prop_act family PictureName 35; the name is state kind 18, told at the paint, at a birth and in the join snapshot) | the host's paint watches index the piece and encode the picture once (BulkWorker); PictureId 442 announces {list, name, SHA-256, size}; a client asks for what it lacks by kind and hash (`coop/content_fetch`, FileWant 443), the host streams it on the File bulk type or denies (FileDeny 444) [?]; the client's paint gate swaps the piece's `filename` to the held `mv_<16hex>` entry, cancels a paint it does not hold, and writes the class default under its content policy's hide | the SHA-256 of the host's normalised picture (an `mv_` name on the client); expression: the host's file, never the client's own of that name; mid-join: a joiner gets every row in use at its world-ready, then Wants, then the gate repaints (`host::OnPeerWorldReady`) |
| the cremator (`cremator_C`, an `actor_save_C`) | placed in the level or loaded from the save; no runtime birth | the object scan's cremator lane (the keyed channel's index, `interactable_sync`) | its save key, the channel's `KeyForActor` (the keyed identity the lane sends); expression: the HOST runs the machine and each client shows it (the lever run crosses as `CrematorState`, a client's press is a `CrematorIntent` the host judges); destroy: none, the machine is never destroyed in play. Its hit on a player: the machine's `addDamage` and `ignite` on a peer's puppet are cancelled on the host and sent to that peer as `CrematorHit` (host to the owner, never relayed, one reliable send per hit, the machine hits again each second so nothing is replayed to a joiner); the owner applies the Blueprint's split on its own save slot (9999 damage and the cremator achievement under 10 health, else 10 damage; an ignite's fuel is clamped to 20-30 s), with the cremator resolved by key only as the damage's source, so a copy the lane does not resolve costs the hit nothing; the host refuses the achievement call for a puppet's burn `[?]` |
| the cargo lift (`cargoLift_C`, an `actor_save_C` with `ignoreSave`) | placed in the level; no runtime birth | the object scan's cargo lift lane (the keyed channel's index, `interactable_sync`) | its level-export FName (a placed actor has no save key); expression: the HOST runs the lift and each client shows it (the direction crosses as `CargoLiftState` after a press and after the lift's own obstruction reversal, a client's press is a `CargoLiftIntent` the host judges); a client presses a still copy to the host's direction and turns a moving one by writing `dir`; destroy: none `[?]` |
| the base computer (`analogDScreenTest_C`, the main desk) | placed in the level; no runtime birth | none: the lane takes the object index's singleton, `console_desk::Instance` | the class's one instance (no key); expression: the HOST runs the short and each client copies it (the host's flag edge crosses as `DeskShortState`; a client's liquid call is cancelled and asked as a `DeskShortRequest` the host judges, a refusal answered to the sender alone); a joiner is told at its ready edge, and a state with no desk here is held until the desk resolves; destroy: none `[?]` |
| the signal desk's back plates and a transformer station's door (`analogDScreenTest_C`'s `panelsState`/`panelsUnscrew`, `generator_C`'s `opened`; the plate prop `prop_computerBackPanel_*_C`) | the desk and the stations are placed in the level; a take-off spawns the plate's prop on the host at the plate's transform | the object index's singleton (`analog_desk::Find`) for the desk and the game mode's list (`IndexOf`) for a station; the plate prop is a keyed host prop | the plates and a door are state, not entities. Expression: the HOST judges a client's ask (`CoverIntent`) and runs it, and sends the plates' byte after the game's own `updPanels` and a door's `opened` after its timeline's end (`doorAnim_TL__FinishedFunc`); a client keeps its desk and door at the host's at those same events; a take-off is answered to the asker (op 5) and the plate's prop is given to the asker's hand (`coop/props/hand_give`, `[?]`); a put-back is asked while a plate is armed in the asker's hand; a joiner is told at its ready edge; destroy: the plate prop is destroyed by the host's put-back `[?]` |
| a transformer station's maintenance door (`generator_C`) | placed in the level; no runtime birth | the game mode's `generators` list | its place in that list (`generator::IndexOf`; -1 when unreadable); expression: the HOST swings it through `openDoor` and sends `opened`; a client's press is a `CoverIntent` the host judges; destroy: none `[?]` |
| the black orb (`npc_orborb_C`) | `blackballSpawner_C`'s tick (a client's own is refused by `spawn_authority`; the host counts each client's laps from its streamed eye and mints that client's orb through the deferred spawn) | the spawn catch and the NPC lane on the host | a host id (an NPC element). Expression: a copy stops, fades and sounds on `OrbEvent` Begin (its own timeline end is cancelled); the host judges the toucher's view at the timeline's end. Destroy: the host's, whatever the verdict, with a Death to a caught toucher. Late join: none owed, an encounter is about 5.1 s (`coop/creatures/orb_authority`) `[?]` |
| the radar blips of the lantern prank (`fakeRadarWalker_C`), the salt event's pile (`saltpile_C`), the jumping alien cutout (`alienJump_C`), the Halloween pumpkins (`halloweenPumpkin_C`), the Ariral fighter's flyby (`arirShip_C`); beside them, in the level on each machine and driven by the host's word (`EventCue` 213, 214), the Ariral ship (`arirShipAppear_C`) and the Antibreather cave's rock (`antibreatherSPawner_C`) | the host's eventer; the pile also the save; the pumpkins the level's `halloweenMaster_C` | the spawn catch's drain (`HostEnroll`) on the host, and one walk of those already standing once its world has settled; a client's game bears none, a pile of its save load and the pumpkins of its level load included (`shared_births`) | a host id (a WorldActor element). Expression: a blip's copy runs no begin play, so the pose alone moves it; a pile or pumpkin never moves and is left out of the pose walk; the cutout's copy is hidden until the host's `EventCue` says it stands up, and hidden again when it has thrown; a flyby's copy plays itself with its tick given back and ends itself; a guest's take of a pumpkin is asked of the host (`coop/props/prop_act_halloween`). Destroy: the host's. Late join: the world-actor snapshot, then "up" for a cutout or ship that is up, the cave's rock and the pumpkins' count (`coop/world/event_show_sync`, `cave_rock_sync`, `halloween_sync`) `[?]` (`coop/dev/story_drill`) |
| the ambient UFOs (`ufo_ballfo_C`, `ufo_boofo_spawn1_C`, `ufo_pillfo_C`, `ufo_joel_C`; the level's `midasufotest_C`) | the gamemode's five timers, which a client refuses; the host's `ufo_*` calls spawn inside the gamemode graph | the spawn catch's drain (`HostEnroll`) on the host, after which the path follows the spawn on the same lane | a host id (a world-actor element); Midas is a keyed level actor with no birth. Expression: a copy runs the UFO's own animation; a ball's turn and ends and a boo's flight spline come in `UfoEvent` and are written over the copy's own roll; Midas's take-off is relayed. Destroy: the host's (a boo, pill or Joel copy gives back its event entry). Late join: the world-actor snapshot, then each flying UFO's path at the ready edge, and the Midas run while it lasts (`coop/world/ufo_sync`) `[?]` |
| the Cookier (`cookier_C`) | no spawn: it stands placed in every world, hidden for good, and its `Run` or `runTrigger` walks it once; a client's own runs are refused | the script gate's watches on both and on each move's end: the host enrols it while its mesh is on (`cookier_sync`, `HostEnroll`) and lets it go when that ends (`HostRelease`), so its element ends while the actor lives on | the element id, for the length of the walk; the client's copy is a second actor beside its own placed one `[V]` |
| the robot cleaner (`prop_roomba_C`) | the save; a spawn; a keyed prop | the prop lanes; the host's mint of its eid announces its `active` (`roomba_sync`) | the save key plus a host id. Expression: the host runs the cleaner and claims its drive while it is on, so a copy follows the pose stream; `RoombaState` carries `active`, applied through the copy's own `use`; a client's tick and pickup are refused and its switch press is a `RoombaIntent`. Destroy: the prop lanes'. Late join: every cleaner's state at the ready edge, and a state that outruns its copy is held until the copy binds (`coop/props/roomba_sync`) `[?]` |
| the butter churn (`prop_butterchurn_C`) and the butter it makes | the save; a spawn; a keyed prop. The butter is spawned by the churn's action 7 on the taker, pocketed into the taker's own inventory, and is never an element | the prop lanes for the churn; for its state, the script-body gate on `playerUsedOn`, `actionOptionIndex` and `ReceiveTick` (`coop/props/prop_act_churn`) | the churn's save key plus a host id (a request and its state name it by that id). Expression: the host's milk and butter (the level state), written on each copy; a crank is an event state that replays through the copy's own action 4; a pour and a take are granted by the host to one asker, whose copy replays its own body and commits. Destroy: the prop lanes'. Late join: every churn's level at the joiner's ready edge `[?]` |
| a vending machine (`prop_vending_C`, and the soda machine) and the coins and items it drops | the save; a spawn; a keyed prop. The coin a client puts in is its own hand prop; the items and the change the host's copy drops are props of their own | the prop lanes for the machine; for its verbs and state, prop_act's family registry (`coop/props/prop_act_vending`) and the script-body gate on `playerUsedOn`, `actionOptionIndex`, `timerCheckStock`, the ubergraph and `loadData` | the machine's save key plus a host id (a request and its state, kind 6, name it by that id). Expression: the host's balance and stock, written on each copy through the family's own `write`, which redraws the item boxes; the prices and items stay the save record's, behind a record gate that refuses a client's record of a machine whole; a coin, a buy and a change are run by the host for the asker, and the asker's coin is destroyed on the host's grant and kept on a refusal. Destroy: the prop lanes'. Late join: every machine's state at the joiner's ready edge, held per eid for a copy not bound yet `[?]` |
| the treasure chest (`prop_treasureChest_C`) and the bee box (`prop_beebox_C`) | the save (both are placed or carried props); a spawn; a keyed prop. The chest's key is a `prop_treasureKey_C` its sphere destroys; the bee box's bees and honey jar are the asker's own hand items, never elements | the prop lanes for the props; for their verbs and state, prop_act's family registry (`coop/props/prop_act_chest`, `prop_act_hive`) and the script-body gate on `actionOptionIndex`, the key's overlap, the lid timeline's end, `playerUsedOn` and `pollinate` | the props' save key plus a host id (`PropActRequest` families 12 and 13 and `PropActState` name them by that id). Expression: the host's flags and honey (`PropActState`), written through the family's own `write` on each copy (a live open runs the chest's `open()`, a joiner's open chest is written open); the chest's open and gold are run by the host for the asker, the hive's bees and honey are replayed by the asker and committed. The wasp swarm of a honey take is the asker's alone. Destroy: the prop lanes'. Late join: every live chest's and hive's state at the joiner's ready edge, held per eid for a copy not bound yet `[?]` |
| a wasp nest (`prop_waspnest_C`) and the swarms it mints (`waspSwarm_C`) | the save (a placed or carried prop; a broken chunk nest spawns its smaller nests); a hit, a dig or a physics damage wakes it (`hitted`), a water volume puts it out (`enterWater`); the awake nest's loop mints a swarm while player 0 is near | the script-body gate on `hitted` and `enterWater` (`coop/props/prop_act_nest`, prop_act family 18, `Apply::None`): a client's PRE cancels both, the host's POST tells the state engine. The swarms are the host's: `waspSwarm_C` is on the world-actor allowlist, so the host's cross as world actors, and a guest's game bears one only from its own bee box or nest (`coop/world/shared_births`). A client's own hit wakes nothing until the host's authority over a client's hit is built `[?]` | the nest's save key plus a host id (`PropActState` kind 7 names it). Expression: one byte, `active`, written on a copy by setting the field and turning its cloud and buzz components on or off, never by `hitted`; the record's `bools[1][1]` is owned by the state kind on every peer. Late join: every live nest's level at the joiner's ready edge, with no transition, held per eid for a copy not bound yet `[?]` |
| a dodecahedron (`prop_dodec_C`) and the lasers it fires (`doohickeyLazer_C`) | the save (a placed or carried prop); fire damage that adds up past 300 wakes it (`fireDamage`, `activate(true)`); its tick lifts it, a timer mints a laser per shot, and when the shots are spent the tick fades its light and runs `activate(false)` | the script-body gate on `activate` (`coop/props/prop_act_nest`, prop_act family 19, `Apply::None`): a client's PRE cancels it, the host's POST tells the state engine. The lifting forces and the shot timer are the host's tick alone (a copy's tick stays off); the lasers are the host's: `doohickeyLazer_C` is on the world-actor allowlist `[?]` | the prop's save key plus a host id (`PropActState` kind 8). Expression: one byte, `isActive`, written by setting the field and the glow component (`eff_doohickey`), and on a false write the light's intensity to 0; never the tick and never `activate`. The light's class default intensity is 0 (its BP's default) and the shutdown fade ends at 0, so a shut-down dodecahedron and a never-woken one look the same and need no third value. The lift moves the host's body, whose pose is the prop lane's `[?]`. Late join: every live dodecahedron's state at the joiner's ready edge `[?]` |
| a rune (`prop_rune_C`, the base of `prop_rune_1_C` and `prop_rune_2_C`) and the altar or explosion that listens to its `grabbed` | the save, or a spawn of the dirt hole's dig or an explosion; the use key's grab (any action of `actionOptionIndex`) broadcasts `grabbed` and runs `setActive(false)` | prop_act's family registry (`coop/props/prop_act_rune`, family 20, `Apply::HostRun`): a client's PRE on `actionOptionIndex` cancels the grab and asks the host, which runs action 4 on its copy for the asker's puppet, so the host's altar is the one that hears `grabbed`; the POST on `setActive` tells the state engine `[?]` | the prop's save key plus a host id (`PropActRequest` family 20, an all-zero verb; `PropActState` kind 9). Expression: one byte, `active`, written on a copy through its own `setActive`. Judge: reach alone (400 uu beyond the bounds); the BP checks no `active` before the broadcast. Late join: every live rune's level at the joiner's ready edge `[?]` |
| an arir crate (`prop_arirContainer_v2_C`) and the slapper (`arirSlapper_C`) or tank shooter its alarm births | the save (a placed or carried prop); a spawn; the use key's action runs the alarm leg (`alarm` set, a slapper or the treehouse's tank shooter, the alarm cue after 0.1 s, the clear after 10 s) and the presser's leg (sparks, the camera's jerk, the punch) | prop_act's family registry (`coop/props/prop_act_crate`, family 22, `Apply::HostRun`): a client's PRE on the graph's entry 2269 cancels the press and asks the host, which runs entry 1955 on its copy; the stub's POST runs the presser's leg on the client's copy, so the jerk and the punch are the presser's own; the host's POST on the graph tells the state engine `[?]`. The press's sparks (`sparksH_cue`), the presser's leg's, are every player's: the host sparks its crate when it runs a client's alarm, and a copy that takes the alarm live sparks unless its own presser's leg is sparking (Ghezra/Multivoid issue 72) `[V]` (the verb drill's crate arm with a witness; reds `prop_act_crate_host_sparks_off`, `prop_act_crate_copy_sparks_off`). The slapper crosses on the NPC lane by its descendant match as today | the prop's save key plus a host id (`PropActRequest` family 22, an all-zero verb; `PropActState` kind 11). Expression: one byte, `alarm`; a copy turns its cue on at 0 -> 1 and off, with the stop sound, at 1 -> 0, and never runs the alarm body. Judge: reach (400 uu beyond the bounds, twice the player's use trace); a press while the copy's `alarm` is set, or while an ask of this crate is pending, asks nothing, and an ask that finds the host's alarm up already is answered with the state to the asker alone, with no hint. Late join: every live crate's level at the joiner's ready edge, a joiner mid-alarm with the cue on and no stop sound `[?]` |
| the ported prop_act families (Ghezra's #360/#365/#369/#370, build 352): Stock's twelve counted props plus the vaccine (scuba mask, brick stack, toilet roll, compost bucket, copper wire, Firetank tank, disc box, pumpkin pie, shrimp bowl, gamer yogurt, librarian candle, pizza, `prop_vaccine_C`), Kitchen's microwave / mini oven / grill, Consume's bite/slice/take, UsedOn's held item on a prop, HostAction's action 4, TorchTake | the save (placed props); a spawn; the use key's action, `playerUsedOn`, `playerHandUse_LMB`, `craftDepleted` | prop_act's family registry through `coop/props/prop_act_kit`: Stock 23 (HostRun: the pizza lid and the candle light asked; the rest told by the host's POSTs), Kitchen 24 (HostRun, a wanted state), Consume 25, UsedOn 26 and TorchTake 28 (AtCommit: the asker's copy replays, the host spends at the commit), HostAction 27 (HostRun with the asker's body). A client's PRE on a shared copy always cancels; a refused commit or an abort sends the host's state back | the prop's save key plus a host id (`PropActRequest` families 23-28; an op byte, the rest zero); `PropActState` kind 12 (Stock: class index, flags, int32) and 13 (Kitchen: the same plus the microwave's remaining seconds, 10 bytes, outside the signature). Late join: both kinds in the snapshot at the joiner's ready edge; a torch holder's begin-play torch reaches a joiner through the join capture (clients clear their own `spawnTorch`) `[?]` until the port drill's join arm |
| the arir lamp (`prop_arirLamp_C`) | the save (a placed or carried prop); a press of its action 4 flips `opened` and runs `open`, which plays its timeline (the lamp slides open or shut) | the switch family (`coop/props/prop_act_switch`, family 14, kind index 7): the script-body gate on `open` at its end tells the state engine on the host, a client's press is cancelled where it enters and asked of the host as the wanted state `[?]` | the prop's save key plus a host id (`PropActState` kind 3, the switch's two bytes with the level always 0). Expression: the field written and `open` run on a live state (the slide plays), `inst` on a joiner's (the snap); the lamp plays no `lightswitch` click, and its record's `bools[1][0]` is owned by the state kind on every peer. Late join: every live lamp's state at the joiner's ready edge `[?]` |
| the fire extinguisher (`prop_fireExt_C`) in a hand or in the world | the save; a spawn; a keyed prop; the hotbar hand item is the game's own rebuilt actor | the prop lanes for the world copy; for the hand, the hand lane's mirror and the script-body gate on `fire`, `shoot` and the player's `updateHold` (`coop/props/fireext_sync`, `fireext_thrust_sync`) | the world copy's save key plus a host id (`FireExtState` op 0, op 3 name it by that id); a hand actor has none, a spray names its slot. Expression: a spray is shown on every peer's mirror of the sprayer's hand, and every peer casts the game's ray from that mirror, so each peer's own fire goes out (transitional until fire itself is the host's); the runaway thrust is the host's, said to every peer as it begins, twice a second and as it ends, and a client's copy shows its foam and sound and never runs it; a client's damage to a world copy is an ask the host judges (`FireExtIntent` op 3). Destroy: the prop lanes'; the thrust lane says the end of a thrust for a copy that is gone. Late join: every spray, thrust and partly spent charge at the ready edge; a state that outruns its copy waits for it, bounded (`coop/props/fireext_sync`) `[?]` |
| the repeater toy (`prop_micRepeater_C`) and its microphone stream (`isStreaming`, the capture `audioStream`) | the save; a spawn; a keyed prop. The stream is begun by the toy's stream button | the prop lanes for the toy; `coop/props/mic_repeater_gate` for the stream | the save key plus a host id. Expression: the stream is each machine's own and no part of the record that crosses. A guest's toy never opens the microphone: on an active client session `startStreaming` never runs, a loaded `isStreaming` says what this machine's capture does, and the record a guest writes says false; the host keeps its own value against a guest's record. A host alone and single player: the game as it is. The voice recorded or streamed through the toy is not the game's: the host's table by element id (`coop/voice/toy_voice_table`) says who holds it, the recording lives in memory on its speaker's machine only. Late join: the table at world-ready `[?]` |
| the GPU mining rig (`prop_miner_C`) in the world or in a hand (the store sells it as `miner`) | the save; a spawn; a keyed prop; a hand take and its drop (the record lane carries the counts) | the prop lanes for the world copy and the hand; for the rig's own state, the script-body gate on `playerUsedOn`, `actionOptionIndex`, `ReceiveTick` and `fireDamage` (`coop/props/miner_sync`) | the world copy's save key plus a host id (`MinerState` and `MinerIntent` name it by that id). Expression: the host's rig holds the counts, the powered flag, the points and the heat, said to every peer as they change (the points and heat at most once a second); a client's copy shows them through the rig's own `upd` and `plugged` and mines nothing; a client's use runs on its copy and is asked, its claim is asked only, the host judging the hand, budget, body and reach and giving a refused item back (within a refund budget per sender); a client's record for a rig lands only when its own drop awaits it and every number is in range. Destroy: the prop lanes'; a waiting state is applied at its copy's bind (the prop bind event), replaced by the host's next state of that rig, or is the oldest of a full table. Late join: every rig's state at the ready edge; a state that outruns its copy waits, the latest per rig, bounded (`coop/props/miner_sync`) `[?]` |
| the dingus (`prop_dingus_C`, `prop_dingus2_C`, `prop_dingus4ugly_C`, `prop_dingus5erie_C`) in the world or a hand | the save; a spawn; a keyed prop; a hand take and its drop (the food claim keeps the record lane from carrying it) | the prop lanes for the copy; for its found state, the script-body gate on `touch` (`coop/props/dingus_sync`) | the copy's save key, which a drop keeps. Expression: the host's found set of keys (at most 64), fed by the host's own `touch`, by a client's report the host judges (sender, budget, key, reach) and by a copy the host births or loads that reads found; each key is said to every client (`DingusFound`, the finder included); a peer marks a copy under a key of the set found as `loadData` does, with no achievement: a live copy when the key is heard, a client's copy at its bind, the host's copy when its birth is drained. Destroy: the prop lanes'. Late join: every key of the set inside the join snapshot; a copy the joiner's world already carries has `isUsed` from the capture (`coop/props/dingus_sync`) `[?]` |
| the living Erie (`eriePlushLive_C`, its evil and good forms), its drags (`erieDrag_C` and its two forms), its chop and its rise | an Erie hold's begin play; a plush's turn; the Erie's own graph; the save (all but the chop) | the one birth rule (`shared_births`): the host's catch enrols each, a client's game bears none but the evil hold's drag at its last hit, its own save load of them refused too; the living Erie on the creature lane (`coop/creatures/npc_sync`, the join's walk for standing ones), the rest on the world-actor lane (`coop/world/world_actor_sync` enrols what stands at the session's start); the bodies that do more are refused (`spawn_authority`) | a host id on its lane, a mirror on every client; the living Erie's graph is parked, its copy posed from the host with its mesh's own yaw, its looks and shows on `CreatureShow`. A client's swing or shot is a `HitIntent`; its feed, cut and pick-up are asked of the host (`PropActRequest` family 41, `coop/props/prop_act_erie`), which runs the Erie's own body; a picked-up Erie's drag hangs in the guest's puppet's hand on the host (`coop/creatures/erie_carry`); a drag's collect is refused on the mirror. Destroy: the host's, through the lane. Late join: the join snapshot `[?]` |

## Keyed props

- **Birth.** A save-loaded prop is caught by the object scan at world start, never by an
  observer. A spawner-born prop fires the initialisation post observer on the host. A spawn-menu
  or toolgun birth runs its initialisation inside the Blueprint, so it is caught at the
  finish-spawning post. A container extract is caught by the host spawn watcher on the
  finish-spawning native seam; the take verb itself dispatches locally and its observer has never fired. `[V]`
- **Identity.** The Blueprint save key is the cross-peer name, minted by the game and read by
  the mod; a receiver writes the host's key into a mirror before its spawn finishes. A host id
  rides alongside. `[V]` Keyed devices the save does not persist are named by the portable
  identity on [architecture.md](architecture.md).
- **Adoption by position, and what it may not take.** A birth whose key resolves to nothing falls
  back to a same-class, same-row scan within 30 cm and re-keys what it finds, which is what keeps
  the per-peer natural spawners from doubling ([props.md](props.md)). `[V]` **A player's hand item
  is not a candidate**: the hotbar actor and every peer's display mirror are real props of the
  right class standing at a peer's hands, owned by the hand lane and destroyed when the hand
  changes, so an adoption binds a wire identity to an actor that is about to vanish on somebody
  else's schedule and the prop the birth named never appears there. The hand axis has one owner
  and both walks that must respect it -- the census outward, this scan inward -- ask it. `[V]`
- **Key uniqueness.** The level's own content carries duplicate keys (present before any save record
  loads, at the same keys and places every load), a clone family of dozens of trash-bit piles on one key among
  them, and a New Game saves them as they are; every identity layer assumes uniqueness. The host is the key
  authority: at enrolment, a keyed actor whose key another live actor already carries is re-keyed with a fresh
  random key, once. The fix bakes into the host's save and every transferred world for an actor that lives to a
  save; an actor that a save's load destroys and re-creates from its records takes its throwaway key with it. A
  dead incumbent's recreate inherits its identity. Clients never re-key. `[V]`
- **A client never authors a save-loaded prop.** Three intent doors route around it: the drop intent for a parked key
  placed after a pickup, the whitelisted births (a reel, a module, a drive, a container extract) the client cannot avoid,
  and a birth a PLAYER's own spawn verb asked for; the host performs all three. Any other client-born keyed prop is
  dropped at the door. `[V]`
- **Who asked, for a client's fresh birth.** The third door cannot be a class list, because the
  spawn menu is the whole catalog and every class on it is also what the world's own spawners,
  morphs and impacts mint for themselves on each peer independently -- a class test would double
  the world. So the birth is admitted on AUTHORSHIP, read at the seam where the VM still holds the
  calling Blueprint frame and gone a tick later at the drain
  (`coop/props/prop_spawn_authoring`). Two verbs: the spawn menu, identified by its CALLER, since
  `ui_spawnmenu_C::spawn` and `lib_C::replaceProp` and the physics-impact component all reach the
  same `mainGamemode_C::spawnPropThroughGamemode`; and the toolgun, whose ubergraph finishes its
  own spawns and so names itself in the native seam's caller frame. The mark rides the pending
  entry to the drain and crosses as an ordinary drop intent -- not a fresh birth, which would
  sleep the host's copy, while a menu prop must fall on the host as it falls here. `[V]`
- **A fun gun's fired prop.** A third kind of verb is the fun gun's own bullet function
  (`fireBulletPrimary` or `fireBulletSecondary` of `prop_funGun_C` and the guns that override
  them): the prop it spawns (the flare gun's flare, the nerf dart, the prop gun's prop) is a
  player's birth and crosses as the same drop intent, so the host's copy flies on every peer.
  A shot actor of the shots lane (the rocket, the sticky bomb, the crossbow's bolt) is excluded:
  its flight stays the shooter's, watchers see a show copy, and its blast is the host's on
  request. Its mid-join answer is that a fired prop is a prop element like any other, so the
  join snapshot carries it; a shot actor is a seconds-long show copy that is never replayed. `[?]`
- **The prop's own save record, beside its birth.** A class that keeps save state of its own --
  a reel's progress, a disc's files -- has that state serialized by the game's own `getData` and
  carried on its own message, addressed by Key and sent behind the spawn row on the same lane, so
  a mirror never starts from a class default. Membership is the class declaring a `getData` below
  `Aprop_C`, read off the live class chain rather than from a list. A record whose prop has not
  arrived parks by Key with no expiry: an element id names an actor, and the whole reason the
  record has to travel is that the actor is destroyed and remade. `[V]` For a birth the host
  spawns from a client's intent, the client's record is the record: the host awaits it and
  publishes nothing for the key until it LANDS, applied at once or from the park, and the land
  publishes it; a joiner seeded inside the wait gets it from that publish. `[V]`
- **A container's contents are not its record.** They are a slice of the shared GObjStack, the
  contents lane's ([devices.md](devices.md)). A thrown container is rebound to its slot of the
  thrower's own array by `loadData`, with no verb fired, so its contents travel as the thrower's
  birth slice after the host's echo binds it, and the host's copy is a transfer in progress until
  that slice lands. A container the host throws publishes its slice at its express. `[RD]`
- **Destroy.** The engine's destroy call is caught before it runs on either role, on every
  route, at the native seam. `[V]` Any other end (a lifespan, a Blueprint-internal vanish) is
  told at its end; the scan is for what is not announced. `[?]` A floppy disc inserted into
  a laptop or a signal server dies into that device's slot through that seam, and an ejected one is
  born through the birth channels with its content on the save-record lane above. The slot itself
  is state on the wire, so the destroy is not the only thing that crosses: the host owns
  every device's slot, a peer reports the outcome of one its own game changed, and the host's
  re-publish is the answer ([base-computer.md](base-computer.md)). `[V]` **An ejected disc is born where the box that
  ejected it turned its own collision off, and the box on the other machine never ran that eject**,
  so it would take the disc through the same overlap the insert uses. A disc is therefore marked IN
  TRANSIT at its own spawn and no device swallows one on any peer while the mark holds. The disc
  itself travels as an ordinary prop birth, on the whitelist a client's fresh spawn needs to reach
  the host at all. `[V]` A desk or radar module is the host's: the host ends the plugged prop, and makes the one an unplug gives back
  at the asker's body and gives it to that hand. A client's own birth is listed only for a module no panel takes. `[?]`
  **A disc consumed by a host verb** (a client's `get_reports`, which the Omega answers by reading the hand and
  destroying the disc): the disc is not a world entity here. It travels with the command as its record; the host
  builds a copy in the puppet's hand for the verb's one call, marked so that neither the copy's birth nor the
  verb's destroy of it is published, and the host answers that the copy was taken. The client's own disc dies on
  the client through the game's destroy, if it is still the disc the press pledged; the hand mirror follows the
  emptied hand. The pledge guards the honest race only (a player who swaps the disc inside the round trip keeps it); a
  forged record can already keep a disc and have its data taken. `[?]`
- **A snack's use** (`prop_snack_C` and below: candy, chips, milk, sushi, soda, and the beer with the wine under
  it). A client's action 4 on a world snack is a request to the host for every call (a sip, an open, the last
  use); a held snack is the holder's own item and asks nothing. The eater is the client's save, so the host cannot
  run the use: the client replays the game's own call on its copy and reports what changed (a use spent, a bottle
  opened), and the host applies that on its own copy within a bound (an open only closed to open and only a
  beer; a use only from a copy with one that is open or not a beer), through the snack's record, and publishes the
  record to every peer from one marked drain per tick. The host's own use and a beer's spill mark the snack the
  same way. A client's mirror is current at each replay and each hold. `[?]`
  **A snack's last use**: the host births the one wrapper, by the snack script's own decision, and ends its copy
  on every peer; the wrapper the client's replay births is destroyed at once and never published. **A requester
  whose copy ended while the host's lives** gets that one snack's birth sent again by the host, to it alone, with
  the host's own count. A snack's pocket or hold is not a use and keeps the take's destroy path. `[?]`
- **The connect reconcile.** Explicit deletes, the claim-tracked snapshot bracket, position
  corrections, and the quiescence-gated divergence sweep bounded by a per-class completeness floor
  and a half-of-the-world valve, then the pile bind ([join.md](join.md)). The join barrier means
  no wire expression lands while the loader's churn runs. `[V]`
- **A workbench** (`prop_workbench_C`, a `prop_container_C` subclass; [props-buckets.md](props-buckets.md)). Its
  identity is a keyed prop's. A client's craft is asked of the host (`CraftAsk`), whose own `craftItem` destroys the
  ingredients and births the results through these prop lanes; the learned recipe goes to each client's save
  (`CraftRecipe`), and a joiner's book is its save's plus the host's whole list again at its world-ready. `[?]`

## Trash piles and clumps

Two different actors are called a pile here, and only one of them is keyless. A CHIP pile -- the
ambient trash a player carries as a clump -- is keyless; its only identity is a host id, and the
pile-to-clump-to-pile transitions
re-skin that id in place under a sync-time context. The grab and a broom's sweep are caught at the
native seam on the clump's spawn, a sweep by the pile the broom's frame names; the re-pile is caught
deterministically at the native seam on the re-pile spawn, which reads the source clump and the
spawned pile in one call. The client's mirror of a resting pile is
the game's own pile actor -- at a join the one the client loaded itself -- and the clump's is the
game's own clump actor, both with the verbs that would author a transition refused.

A clump is also a form the entity RESTS in: one that came to rest on a simulating box, on a slope
or under a busy hand never turns back, and the game saves and loads it as a clump. So a clump at
rest is enrolled, captured, expressed and bound exactly as a pile is -- the census and the capture
take both forms, the snapshot's keyless row names either class, the joiner binds its own loaded
copy of the row's form at the save-time position and parks it (tick and physics off: the host
authors its pose), and the row is followed by a to-clump convert at the entity's current
generation, without which every later pose of it is held. The key on a row says which form the
save held: an entity that changed form in the join window is materialised as it is now, and the
joiner's copy of the old form is retired at the key. `[V]` The key and its form are the blob
capture's: the capture is the only writer, an id sits in exactly one of the capture's pile and clump
maps, and the row is the key's one carrier (no convert repeats it). The snapshot drain is keyed by
id and resolves each to its element's current actor at its turn. `[?]`

A DISPENSER pile (`trashBitsPile_C`, the "uses 6 of 7" one) is the opposite: it is a save actor,
bound to the host's at the join by its save key. Its two counts are state the host tells by element id,
a client's take is asked of the host by that id, and its end at the last bit is the ordinary destroy.
Every fact and every open item is on [piles.md](piles.md). `[?]`

## Held items

A physics grab puts the prop in the physics-handle slot; the local stream's new-held edge
broadcasts it, and a freshly dispensed item born keyless is minted a key there. `[V]` The hotbar
hand item is not a world entity: the game destroys and respawns it on every switch, so it is
player expression on [players.md](players.md), excluded from the object scan and the prop
pipeline. `[V]` A pocket pickup is the destroy seam; a place is the drop intent. `[V]` A client's row on a prop (push, throw, vacuum pull) parks the host's copy, and the take of the client that moves it fits as driven (`prop_act_host`; `vacuum_drill`). `[?]`

## Characters

The host catches every deferred spawn of an allowlisted character class at the native seam, on
every route, and enrols it at the next pose tick, but the births each player's game makes for
itself (`coop/world/shared_births`); a client's own spawn of one is cancelled, but for the few that file names. Characters that loaded with the
level are enrolled by the object scan `[?]`. A save-persisted character on a joiner is adopted by class after a
deferred poll, never by key, because the kerfur's key is random per peer. Pose is a batch, rotated fair-share past
a batch's worth. A destroy is caught before it runs; a self-destroy inside the Blueprint is found dead by the pose
walk and retired. `[V]` A client's mirror of a character is stamped as the native spawner (`spawner_stamp`): the
constants a class's own spawner writes between the two spawn halves are written there too. `[?]`

The wisp swarm's spawns are `EX_CallMath` from the swarm trigger's graph and are caught at the
native seam as every creature's; the ambient sky wisps are host-authored, their spawner
cancelled on clients and their colour variants allowlisted. A wisp mirror's landing edge is replayed from the stream;
the swarm, white and fire wisps' mirrors keep their actor tick, whose work is per-viewer cosmetic; its self-destroy is
retired at its end of play `[?]`. `[V]` for the swarm wisp and for the coloured ones.

**A creature's event count.** A creature that calls `lib_C::setEvent` (the krampus, the orb, the ariral, the kerfur Omega among
them) moves the gamemode's event count, which drives a peer's threat music, its sleep refusal and its save gate. Its mirror's
own calls are refused once the relay binds it; the host's count for that creature crosses whole by its element id and is applied
to the mirror's registration, after the mirror's own registrations from before its install are taken back, and taken back again
at its end (`coop/world/creature_event_relay`). The killer wisp, the fossilhound, the antibreather, Wolfgang and the egg compute their
event from the local camera, render state or player 0 and keep their own per peer. `[RD]`

**A parked creature's brain.** A mirror of the zombie family, the fossilhound or a coloured wisp runs none of its
Blueprint's event graph but what a table names, what a viewer sees: the footstep notify, the zombie's climb step, the fossilhound's per-viewer
loop, a wisp's fade and look (a wisp's touch would move, quit or save the client's own game; the touch a guest does get runs on the host's word, `coop/creatures/wisp_touch`). It is marked when it is
born (between the two halves of its spawn, or at the bind of a client's own save-loaded twin), and the graph watches
(`coop/creatures/npc_mirror_brain`) refuse every other entry of a marked mirror. What its BeginPlay set up for the eye
is done by our code after the install: the zombie's animation instance, the fossilhound's mesh parent, animation instance
and owner, the fire wisp's dark body. The zombie family's skin and gait, and whether it and the fossilhound are hidden and
solid, are the host's, sent as looks, and so is a zombie's climb out of the ground: the copy's own timeline runs it from the host's place `[?]`. A client's own creature of these classes is never marked and runs whole. The mark
is the actor's slot and the slot's serial, so a recycled address is never a mirror, and it ends with the mirror. `[V]` for the coloured wisps' refusals, `[RD]` for the others'.

**A client's hit on a parked creature.** A client's swing ends in the struck mirror's `addDamage` with the player as the
damager. The call is watched (`coop/player/hit_intent`): the client plays the zombie family's hit feedback
at once (the fossilhound has none), sends the creature's element id with the claimed damage, the point struck and the
impact, and cancels the call. The host judges the swing against the sender's held item and its reach data, its reach
from the eye the host holds for it, that the sender's newest streamed aim faces the point (within 60 degrees, in 3-D; eye
and aim are captured when the intent arrives), the sight to the point and the point's distance from the creature,
cuts the damage to the item's most and runs the creature's own `addDamage` with a null damager; health, death and
the destroy are the host's, and nothing is answered. The swinger's liveness is judged by the health its pose stream
carries (a dead player's pose says 0, and the puppet's `dead` flag is never set by a peer's death): at most 0 refuses
the swing `dead`. A zombie the host kills this way leaves its ragdoll body on the host alone: the body's class has no
lane (owed). A ranged tool's hit is not a swing and is refused. `[RD]`

**The Geom Octa.** It is a character of the NPC lane. The host's night roll (an Octa, or else a night egg) and the
Tools window's button are caught as every birth is, and the allowlist gives
either an element, so its identity, its spawn on every peer, its pose and its destroy (its own rise-away
despawn included) are the generic ones. A client's roll is refused (`coop/world/spawn_authority`), so a client
mints neither the Octa nor the egg `[V]` (`octa_drill` births, measure); an Octa its own menu or toolgun would
make is asked of the host with the cheats right (`coop/cheats/menu_click`, `birth_press`), else refused at
the deferred spawn and the player told (`coop/world/shared_births`) `[?]`.

*The mirror.* It is marked between the two halves of its spawn (`coop/creatures/npc_mirror_brain`) and runs
the game's Blueprint for the eye, with the twelve entries that decide refused (the wander, the target, the
leave, the fire verdict); its actor tick is kept for the turn toward its target. The mirror tick is a column of the
family table (`npc_mirror_families`): the wisp, the Octa, the deer and Wolfgang keep the actor tick, most other characters lose
it, and the movement tick is always off. `[V]` (the refusals: `octa_drill` measure; the kept tick `[RD]`)

*The attack.* The host's two decisions cross as `GeomOctaEvent` (`coop/creatures/geom_octa_sync`, the default lane,
behind the Octa's `EntitySpawn`): an Aggro (the target as a player slot, an element or none, and the Octa's count
of fire verdicts) and a FireVerdict (that count, and whether it fires again). The client replays the Aggro as a call
of its own Octa's event `aggro` with the target's counterpart (the host's player is the host's puppet there) and
answers its own refused fire-finish notify with the newest verdict kept, replaying the notify once with the
answer written into its overlap read (`coop/creatures/geom_octa_relay`). The look is the client's own Blueprint
running a few moments behind the host's; every outcome is the host's. `[V]` (`octa_drill` attack)

*Two lasers, one beam.* Each peer's Octa runs its own `fire()`, so the host's laser actor and each client's are
two actors drawing one beam. The client's blast is dissolved by the explosion lane with no request (the laser is
none of its request kinds), and the host's arrives as `ExplosionSpawn`: one explosion per shot. `[V]` (`octa_drill`
measure: the client's applied blasts equal the host's captured ones)

*The join.* The joiner's snapshot carries the Octa and, for one mid-attack on a target the wire can name, one
Aggro to that slot (the target now, the verdict count now). Its graph starts the attack from the beginning, shows
the host's freshest decision and runs about one chain (some twelve seconds) behind. An Octa between attacks, or
attacking nobody, sends nothing; the joiner's next Aggro is the host's next. `[V]` (`octa_drill` join; with
`octa_red=no_join` a verdict arrives with no Aggro and the arm fails). Named limits: an attack on an ATV is
relayed as none (an ATV is no element), so the look idles and its blast still arrives; a joiner's look runs behind.

## Event actors

The lane has its own disjoint, name-matched class list (the event classes load lazily), a full-rotation pose batch, a
spawn that carries scale and a class-interpreted birth blob, and a dead-retire in the pose walk for the actors that
destroy themselves at an event's end. Every birth of a listed class is judged by `coop/world/shared_births` and caught
on the host at the native seam, a graph spawner's included (the pyramid's, the jellyfish path's, the story events'); on
a client the story creatures' own bodies are refused, so a mirror arms no gameplay. A heading that lives outside the
actor's rotation streams as an auxiliary yaw. A mirror's tick is parked and whatever component its class simulates with
is stopped, found from the class's members, so the pose drive alone moves it. `[V]`

**The Bad Sun** is the event actor no mirror expresses: every peer runs its own `badSun_C` copy and its harm is local,
so nothing crosses as a pose. Identity: none, a copy is found by class. Birth: the save (a joiner's copy comes with
the join blob) or `Spawn Bad Sun`. Existence is the host's, through `coop/world/weather_badsun`: the host's spawn and
its copy's `remove()` send an absolute present or absent, a client's own spawn is refused at the script-body gate, and
a joiner is seeded at its world-ready. A client keeps exactly one copy. End: each copy's own fade; the host's absent
destroys an inactive copy at once and leaves an active one to end by its own clock. The wire half is `[?]` until the
lane's drill runs; the Blueprint routes are `[RD]`.

**The materialisation window.** A mirror's component delegates bind during its begin-play, inside
the finish-spawning call, while its row is installed only after that call returns; so for a
moment a row lookup answers "not a mirror" for an actor that is. The window is published as a
scope with the actor being installed. The predicate is "the actor is a mirrored actor, or it is
the actor being materialised", never "some mirror is being born right now": registering the new
actor's collision fires delegates on other actors it lands on, and the loose predicate resolved
those under the wrong id. `[V]`

## The kerfur

The game gives the kerfur no stable identity and it has two forms of two classes. One host-only
kerfur id spans both; the rendered form is an ordinary character or prop mirror at its own
element id, rebound in place on a conversion with one transition broadcast. The conversion verbs
are Blueprint self-calls the script-body gate sees on every route: a client's gate refuses the
verb and asks the host, so a client never converts a kerfur and never holds a form of its own
making; the host's verb, its own or a request's, converges at its return on the successor captured
at its spawn through the gate's window. A captured conversion prop is tracked but its generic spawn
broadcast is suppressed, so exactly one lane expresses it; the conversion's disc is an ordinary
keyed prop, expressed where every fresh prop is. The eye camera both forms carry is a child actor,
which the game itself excludes from its world-object universe; the identity layer excludes child
actors at every surface for the same reason. `[V]` The camera lanes still key it as a device: the walking form's by the creature's element id and `cam` (`e:<eid>/cam`, hashed; `coop/element/portable_identity`) `[?]`. A security camera is otherwise a keyed prop; what the laptop's user does to one (the pick, the aim, the name) is the host's word, by `coop/interactables/laptop_camera`, and a joiner is sent it at its world-ready `[?]`.

The id is RELEASED when the kerfur dies for good rather than converts, at the seams that can
decide that: the conversion converge, on each branch where the verb destroyed the old form and no
successor appeared; the prop destroy chokepoint, for a kerfur prop that dies outside a conversion
verb; the character destroy PRE, for a destroy that is visible to it; and the retire at its end of play,
for one that is not. A conversion reaches none of them. The release went unwired for a long time,
and while it was, a dead kerfur kept its record and its element id kept answering "kerfur" once the
registry recycled that id. `[V]`

## Deployables: the hook and the rope

- **Birth.** Nothing catches it. The firing player already holds a pointer to its own deployed
  hook, so the owner polls that one field and the other peers learn of it from the owner. The
  pointer is precise in a way a class scan is not: a variant of the hook class is placed by the
  level and attaches itself in its own begin-play on every peer, so a scan that adopted by class
  would express a hook the world already has once. The field is also left dangling when the game
  destroys a hook without clearing it, so every read is liveness-checked first. `[V]`
- **Identity, and it changes hands once.** While the field names the hook it is
  `(owner slot, sequence)`, outside the element registry, the shape the owner-entity lane already
  uses for a peer-owned thing every peer must see. The game clears that field the instant the
  second end anchors, while the actor lives on -- that edge is the handover, and the pair survives
  it: the anchor moves who may write the hook, it does not rename it. `[V]`
- **The handover carries the actor's own save record**, which already names both attach keys, both
  component names and the cable length. The host builds the record it applies rather than taking
  the sender's -- class, save key and base transform are its own, the cable length is clamped, and
  every attach key that resolves is reach-checked -- then hands it to the actor's own load verbs.
  The record does not carry the two attached flags, which the game writes only inside its attach
  verbs; the host restores them, because without them the game destroys the hook on release
  instead of returning the player's item. A mirror deliberately keeps them clear, which is what
  stops every peer minting that item. `[V]`
- **An anchored hook needs no pose on the wire.** The load path re-resolves both attach keys in
  the receiver's own world and re-attaches, so every copy is parented to that peer's own copy of
  whatever the hook is tied to and derives its pose from it. A hook tied to the ATV rides that
  peer's ATV. `[V]`
- **Destroy.** While the thrower holds it, its end of play has the owner announce it `[?]`. After the
  handover the host hears its copy's end at the engine's end of play and names it gone by its
  save key (`HookRetrieve`) `[?]`. An anchor actor dying needs no word of its own: the game
  binds both anchors' destroy on every peer, so each copy retires itself on the same event. `[V]`
- **Late join.** The owner's keepalive re-announce covers a hook still in its thrower's hands. An
  anchored hook is in the host's save and a joiner boots it as a real actor; the host also replays
  every hook it has adopted at the joiner's ready edge, for the window between that joiner's save
  capture and its world-ready, and the joiner skips the ones whose key the game already resolves.
  The load path is what registers a key, so a resolvable key is exactly the set the save gave it.
  `[V]`
- **A prop a hook is tied to.** The constraint exists on the HOST and nowhere else, whichever
  peer fired the hook (`coop/items/hook_constraint`): a client's game breaks every tie a hook of
  the lane's classes builds on it, in the frame that built it (a post watch on `makeAttachments`, `[V]` on the rig: `hookdrag` on `72742a09`, every role), and the host ties
  a client's hook on its own mirror of it, against that client's puppet, from the bite the owner's
  state names -- the actor's key and element id, the component, the head in the component's frame,
  and whether the hook flew before it bit, which is what wakes a frozen prop. Every prop under a
  hook constraint on the host is claimed into the driven-prop channel (`coop/items/hook_prop_claim`
  reads the host's own hooks, the adopted ones, the tied mirrors, and the save's and the level's
  own hooks through the shared scan), streams while it moves, and every other copy is parked and
  follows; the end edge closes the stream once it rests (`coop/props/prop_drive_host`). `[V]` (the
  driver: a client's hook dragged a prop 308 cm on both peers, 0.1 cm apart at the end; two peers'
  hooks on one prop, 2.8 cm median apart, 0.0 cm at the end). Two hooks on one prop are two host
  constraints on one host body. The velocity hand-back and the hand-take end are `[?]`: every
  measured end edge fired at |v| = 0. ANCHORED phase: `processKeys` -> `makeAttachments` rebuilds
  the constraint on every peer against that peer's own copy, and the same seam breaks it on every
  client, so the host's is the one constraint and the other copies are parented display -- `[V]`
  for the seam on an owner-phase build, `[?]` for an anchored build, which no run has staged.

## Explosions

- **Birth.** The host's own game spawns every explosion that exists: its capture watch on `explosion_C`'s begin-play
  reads the class, the transform and the blast parameters. A client's game spawns none: the deferred-spawn post nulls the
  result of every explosion birth and destroys the actor by a posted task (`coop/world/explosion_sync`). `[V]`
- **Identity: none.** No element, key or id is made for an explosion. The one name the wire carries is the actor the blast
  must not hurt, as an element id or a server box's id, so a copy spares the same actor the host's did. `[V]`
- **Expression: the host's spawn, fanned out.** The capture is sent as `ExplosionSpawn` to every
  world-ready client, and each spawns its own copy natively at the host's place inside the lane's own spawn
  scope, which the birth seam leaves alone. What a copy may still move is
  listed in `coop/world/explosion_parking`: its own player's damage and knock-back, the scorch. `[V]`
- **A client's request.** An explosion a client's own player is responsible for is requested, not made: its dissolved birth
  sends `ExplosionRequest`, and the host judges it and spawns the blast with its own parameters for the source
  (`coop/world/explosion_request`, `explosion_recipe`); the capture above then carries it to every peer, the requester included.
  Three kinds, told apart at the dissolved birth by its source: PROJECTILE (a rocket or sticky bomb the client fired, named by
  the `ShotReport` its launcher's fire body sent, the point read from the projectile), HAND (an armed grenade, antique grenade `[?]`, lemonade or pipe bomb, or a fired
  rifle, that is the client's hand view, the point read from the hand item) and SELF (the client's gasoline-pilled body: no point on the
  wire, the host blasts at the sender's puppet with the pill level). A request has no identity of its own: a shot is the shots
  judge's record (its ring of 128) until its blast spends it, its life ends or the ring's cap evicts it. `[V]`
  SELF also carries the desk's cold swap blast at a player (no point and no pill level), which the host performs while its
  own desk is on. At a desk that is on, the host cancels its own plug of a module that a guest holds, syncs or moved last
  (`coop/props/module_hand`); a guest's game asks only for what its own player does at a slot. `[?]`
- **An ATV a client syncs.** The ATV's own `explode` runs on its syncer's copy, which ejects the driver and
  spawns a blast that the client's birth seam dissolves; the client sends `AtvExplodeRequest` (the ATV's key and
  whether the story event's trap fell in that frame), and the host judges that the sender is the ATV's syncer
  and that the ATV has not just blown, then spawns the blast at the ATV's own `tp`
  (`coop/world/explosion_request_atv`), which the capture above carries. The ATV is blown until its syncer's
  health is back at 0 or above, the game's own re-arm. A host-synced ATV's death runs natively and needs no
  request. `[?]`
- **Not requested here.** Every other source (a prop broken, a device run but the desk's, a prop lit) is its trigger's
  lane, whose host copy explodes natively and so reaches the capture; a break by its author is asked of the host
  (`coop/props/container_break`). A projectile of the client's with no shot sent is not requested and is counted. `[V]`
- **A cord a player plugs.** A cord's link (its prop's `socket`, the cord's `socket`, the socket's `cord`) is
  the host's: a client's own press and release run the game's verbs, and their outcome goes to the host as a
  `CordLinkState` claim (`coop/interactables/cord_sync`); the host checks the sender, reach and its own drag, applies
  the game's occupied-socket rule and answers with the link it now has; every change is broadcast, and a joiner is
  seeded with every corded prop's link, plugged or not, which also repairs a cord its save plugged. A level socket is
  named by its key, a generator's outlet by its owner prop's key and its component.
- **A coffee device a player uses.** A press of the coffee vending machine or the coffee maker is a request the host
  performs: a client's own press is cancelled at the gate and goes as a `CoffeeActionIntent` naming the device by its
  key (`coop/interactables/coffee_intent`); the host checks the sender's reach and that the key names exactly one of
  the two classes, then runs the game's own action with the sender's puppet as the player, so the debit crosses by the
  balance and the cup by PropSpawn on the Default lane. The maker's state is its save record, published by the host after a brew
  and after a fill (`coop/interactables/coffee_state`) and applied on each client through the record's own `loadData`;
  the fill (a cup or a bag touching the maker) is the host's, a client's own run of the hit handler is cancelled, and
  the cup's destroy crosses by the native destroy seam. A client's record for a maker or a bag is refused, except the
  one behind its own drop. The maker's power follows the cord lane on each peer and is not in the record.
  A joiner's maker and bags arrive with the prop snapshot's records. `[V]` (`coffee_drill`)
- **A salt rocket a client lights.** The rocket's own fuse and thrust run only on the host: a client's gate refuses its `attemptIgnite` and its `ignite`, and a light its own player's lighter or torch made goes to the host as `PropIgniteIntent` (`coop/props/prop_act_fire_ask`); the host checks the sender's reach and the tool its hand held, performs the verb on its copy, and its `fire()` puts the rocket under the drive claim (`coop/world/salt_rocket_flight`) until its blast, which the capture above carries. `[V]`
- **Destroy.** Nothing crosses. Each copy ends by the actor's own lifespan, 10 s by the class default.
  `[RD]`
- **Late join.** None: a one-shot cue, not re-sent; a request's state clears with its session. `[V]`

## Shots the host makes (shot rows 8 to 13, 15 and the effect rows 16 to 18)
 A hosted row's actor is the HOST's, made from a judged `ShotReport`; its begin play traces, damages and blasts
(`coop/shots/shot_hosted`). The client's own is never made: a cancel row's body is cancelled, a reach row's overlap cut
(both only after its `world-ready` and `joined`), a dissolve row's held actor dissolved at the host's confirm. A hosted actor's `addDamage` on a puppet reaches the puppet's owner as a nameless hit (`player_damage`). `[?]`

| Row | Host makes | Identity | Expression | Join |
|---|---|---|---|---|
| 8 fireball gun | `fireball_C`, enrolled; its own tick blasts | world actor | mirrors on every peer in flight with no begin play; the blast by the explosion capture | re-sent to a joiner in flight `[?]` |
| 9, 10 kavotia, Igetis | `kavotiaShot_C`, `tentacleBallShot_C` | none | flash by the cue, blast by the explosion lane; the beam (`eff_kavotiaShoot`, its cancelled fire body's) drawn on the shooter's own gun and, by the cue, on every watcher's mirror of it (`coop/shots/shot_show` PlayBeam; `[V]` shots drill kavotia; igetis `[?]`; red `shots_beam_off`) | instants, no replay `[?]` |
| 11 doohickey | `doohickeyLazer_C`, enrolled | world actor | mirrors with no begin play (`spawn_authority`) | re-sent to a joiner `[?]` |
| 12 sonic gun | a push of the host's props | none | the props' own lane | an instant `[?]` |
| 13 evil Erie hold | `erieDrag_C`, enrolled | world actor | mirrors on every peer, the shooter's too | re-sent to a joiner `[?]` |
| 15 plunger | `plungerProjectile_C`, enrolled; the frozen plunger is a prop | world actor, then a prop | mirrors on every peer, then the prop lane | re-sent, then the prop snapshot `[?]` |
| 16 to 18 the effect rows: cookinator, zero-g gun, disintegrator | `cookItem` on the host's raw food; `comp_zerog_C` (about 12 s of floating) or `comp_disintegrate_C` (its tick destroys its owner at about 2 s) added to the host's body | none (the target's own elements) | the target's birth, motion and destroy by the prop lane; the zero-g look is `ShotEffect` (385), the `eff_zgrav` emitter on each copy's root, never the component (a prop mirror simulates); the disintegrator has no look (a mirror the game destroys has no counted teardown) | transient: not replayed, place and existence by their own lanes `[?]` |

## The ATV

- **Birth.** The save places an ATV, or the host's own game spawns one at runtime. The host's index
  (`coop/interactables/atv_index`) files every live ATV under its game key and announces a key it gains with
  `AtvSpawn`; a client's mirror (`atv_runtime_mirror`) is spawned carrying that key, parked until its world is
  ready. `[V]`
- **Identity.** The ATV's own game key, on every peer. An ATV a client spawned, if one can be, is unknown to the
  host's index; a sit in it is answered `unknown_atv` and the client dismounts. `[?]`
- **Authority: the seat and the syncer are the host's table.** `AtvEntry::occupantSlot` (the seat) and
  `syncerSlot` (who writes the rig) are decided by the host alone (`coop/interactables/atv_authority`): a client
  asks with `AtvSeat` (sit or leave) and `AtvTakeover` (a grab), each judged and answered with `AtvAnswer`; the
  host's own player is judged by the same table. The three are never aliased: the host's index row (the birth
  owner), the occupant, the syncer. Passenger seats: `coop/interactables/atv_passenger_judge` (`docs/vehicles.md`). `[?]`
- **Authority: the wheels and the spare are the host's.** Which tyres are on and whether the spare is change on the host's
  copy alone. A client's wheel unbolt, fit, stow or spare take, and a wheel knocked off the copy it syncs, is cancelled at the script gate and asked with `AtvPartIntent`;
  the host judges it and runs it, the wheel's birth crosses as the host's, and presence follows in `AtvState`
  (`coop/interactables/atv_part_intent`). The battery's fit and unscrew are `AtvRequest`'s (`coop/interactables/atv_gate`). `[?]`
- **Expression: the syncer's stamped stream.** The syncer streams `AtvState`; a client's reaches the host alone,
  which applies only its syncer's blocks and re-sends each, marked and stamped with the seat and the syncer, to
  every other client. The host's own copy streams while it syncs. Every machine follows the stamp, yielding to
  an answer or a stamp that names another occupant or syncer through the game's own dismount or a dropped grab.
  `[?]`
- **Expression: the syncer authors the damage and the death.** A copy that does not own the ATV's tick cancels
  its `addDamage`, `exploded` and `explode` (`coop/interactables/atv_damage_gate`, beside the collision guard) and
  takes the health from the syncer's condition block. The death is the owner's own `explode`, whose blast is
  dissolved at the birth seam, and the host's blast that `AtvExplodeRequest` asks for (the explosion section
  above). The story event's trap is the host's state: the stamp's bit 4 (`kAtvTrap`) carries it to every copy,
  and a client whose trap fired tells the host so in the request. `[?]`
- **Destroy.** `AtvDestroy` from the host, for a key its index pruned; the client destroys the mirror or the
  native twin under that key. `[V]`
- **Late join.** The connect snapshot stamps every live ATV with the host's table and its trap and sets the adopt
  flag, so a joiner places its copy once whoever syncs it; a joiner sends no request before its world is ready.
  `[?]`

## Plants

- **Identity.** The plant's save key, on every peer: a joiner's load already holds the host's plants under the same keys,
  so a plant is found by key and spawned only where none stands under it. A plant that has no key yet is minted one by
  its own `getKey`. `[?]`
- **Expression: the host's state.** The host runs every plant and sends `PlantState` for each (its class, row, place,
  values, pot and `hideDirt`): at once on an edge a viewer sees, every few seconds while a value changes slowly, and for
  a plant it has never sent. A client applies it by key through `GrowingPlant::Apply`, which refreshes the plant's meshes
  from the values. A client's copy does not tick: the plant's tick, the herb's `grown`, a sprinkler's timer and a growth
  area's tick are refused at the script gate (`coop/world/plant_gate`), and the spawners (the winter bush, the spore's
  hit, the church's herb) are refused in `coop/world/spawn_authority`. `[?]`
- **Expression: what a client's player does.** A client's water, harvest, removal or a seed it planted is the only change
  a client's copy can show, and it goes to the host as `PlantEdit` (the changed values in a mask, the row, or the end);
  the host judges it first (`coop/world/plant_edit_gate`): a key no other holds, a planting of the class of its own
  `list_farmPlants` row, in the sender's reach and, if it names a pot, an empty one it holds, every value inside a bound. A
  passing edit is applied to its plant (a planting is materialised under the client's key) and its next `PlantState`
  answers. A ripe crop's harvest is not run on the client: it goes as an edit the host runs on its plant, so the yield is
  the host's. A refused edit of a plant it holds is answered with that state, a refused planting with the plant's end; a refused removal is not answered.
  A lethal hit on a plant is refused on a client (`coop/props/prop_damage_gate`): the plant's end is the host's. `[?]`
- **Expression: the growth area's glow** is the host's alone to spawn and crosses as a cue (`coop/world/event_cue_sync`).
  `[?]`
- **Destroy.** `PlantState` with `alive` 0 from the host, for a plant missing from its list; the client destroys its copy by
  key. A client that destroys its own copy tells the host with a `PlantEdit` end. `[?]`
- **Late join.** `QueueConnectBroadcastForSlot` marks every plant pending, so the next host poll sends each again; a
  client applies a state it already holds without effect. `PlantState` is not sent before a world is ready. `[?]`

## The dupe matrix

Every place two seams can express one actor, and what deduplicates it:

| Overlap | Dedup |
|---|---|
| the initialisation post observer and the finish-spawning post (a menu spawn) | one processed-initialisation latch `[V]` |
| the connect snapshot and a live spawn during a join | the receiver's exact key and id dedup; registering a mirror is idempotent `[V]` |
| a re-seed and a second peer's connect snapshot | additive with no bracket; the receiver dedups; no sweep re-arm `[V]` |
| the kerfur converge and a re-seed re-expressing the kerfur | the known-keyed mark, the kerfur skip in the incremental express and in a dead element's retire `[V]` |
| a client's save-loaded pile and the host's pile id | the position bind retires the client-local identity `[V]` |
| a client grabbing or sweeping shared trash and the host's authoring | the client suppresses the native grab and sends an intent, and refuses its broom stroke whole and sends what the stroke read of its holder; the host performs both, so a client authors shared trash by neither `[V]` |
| the creature and world actor lanes on one birth | disjoint allowlists; one spawn catch parts them at its drain `[?]` |
| a nested deferred spawn stealing a pending id in the post observer | correlation on the parameter pointer `[V]` |
| a client's own conversion of a kerfur, and the host's | none of a client's exists: its gate refuses the verb and asks, so the host's is the one conversion `[V]` (`kerfur_convert_drill`); for a gamer or coloured kerfur's box the verb is its own `actionOptionIndex` at the turn-on action `[?]` |
| the kerfur's eye camera and the whole prop identity universe | its key in the camera lanes on the walking form is `e:<eid>/cam`, hashed, the same on every peer `[?]`; child actors are excluded at six surfaces `[V]`; the base computer's five loose parts alone are not: each machine writes the same key on its own five and the host enrols them (`coop/props/named_child`) `[V]` (`pc_parts_drill`), its own destroy of one crosses as any prop's does, a guest's does not, and a joiner's that no row claimed goes with the sweep `[V]` (`=gone`) |
| a joiner's save-loaded anchored hook and the host's replay of the same hook | the host mints the save key, and the joiner skips a key the game already resolves `[V]` |
| a level-placed hook variant, which attaches itself on every peer | it is not in the lane's class table, and the owner's own field can never name it `[V]` |
| a conversion's fresh prop and the generic spawn seams | the captured form is tracked and its broadcast suppressed `[V]` |
| a joiner's save-loaded Bad Sun copy and the seed's present, or the host's live present | the apply counts the live copies first: one copy is left alone, none is spawned, two are logged and not repaired `[V]` (the drill's rejoin) |
| a client's menu-spawned prop and the host's copy of it, spawned from the intent | the client's own actor IS the mirror: the host sets the client's key, and the echo resolves it back to that actor and converges its pose instead of minting a second `[V]` |
| a client's own rocket, sticky bomb, held grenade (the antique one too), lemonade, pipe bomb or rifle, or pilled burn: the client's birth of its explosion and the host's blast its request makes | one blast: the client's birth is dissolved and never spawns; the host's blast reaches every peer as `ExplosionSpawn`, the requester included `[V]` (the request drill's arms; the antique grenade `[?]`). A held explosive has one fuse, its holder's: a copy in another player's hand is held one step short on every peer, the host included `[?]` |
| a grenade, lemonade or pipe bomb a client threw: the two copies' fuses, each counted on its own machine | one blast, the host's copy's: a client's copy is held one step short of its end until the host's destroy (`coop/props/prop_act_touch`, PRE watches on the counting bodies); a throw the host has not answered by then ends on the client without the host being told `[V]` (`explosion_drill=fuse_client`: grenade and pipe bomb). A flare grenade, comet or lithium piece: a client's copy never runs its blast; the client tells the contact and the host runs the body on its copy (`coop/props/self_end`) `[?]` |
| a joiner's save-loaded ATV and the host's announce of the same ATV | the joiner resolves the announce by key (the lane's row, else the game's key map) and adopts the copy it holds; it spawns a mirror only for a key it holds none under, and the host's set edge (`AtvSetComplete`) removes the save's ATVs the host has dropped `[V]` (`atv_spawn_drill`) |
| a rocket or crossbow bolt fired by one peer, and the show copy every watcher within 40000 cm makes of it | one shot actor: the shooter's own is the game's; a watcher's copy is a mirror spawn with its tick, physics and collision off (a copy that will not turn off is destroyed). A bolt's or the witch car's rocket's copy is moved by the lane and stopped by world geometry, ended by the blast ask's SPENT cue (refused asks too), its impact or its life. An RPG rocket's copy is only set to the shooter's streamed poses, made for a watcher past 40000 cm too from the first pose's replay, and ended by SPENT, its life or 5 s with no pose; the host's own rocket is never expressed as a world prop (`host_spawn_watcher`, `prop_census`), and no census, sweep or snapshot counts a copy `[?]` until the drill's arms; an RPG's rocket and its aim point stream their flight from the firing peer ([shots-rpg.md](shots-rpg.md)) |
| a client's light on a salt rocket and the host's | one fuse: a client's copy never runs `fire()` (its gate refuses the light and asks); the host lights its copy and drives its flight `[V]` (`fire_ignite_drill`) |
| a client's local sit or grab of an ATV and the host's table | one seat and one syncer: the client acts at once, asks, and yields to the answer or stamp that names another; the host drops a block from any slot that is not the ATV's syncer `[?]` |
| the host's idle stream and a client syncer's stream of one ATV | the host streams an ATV only while its table names the host; until the hand-back a client syncer's blocks are the ones applied and re-sent `[?]` |
| a client's plug of a cord and the host's | one link: the client's own verb runs and its outcome is a claim; the host compares, applies the game's rule and answers every claim, and a client copy's stretch break is refused `[V]` (`cord_drill`) |
| a client's press or fill of a coffee device and the host's | one run: the client's body is cancelled at the gate (the press is sent, the hit handler is counted) and the host performs it once; the maker's flags change on the host's copy and reach a client as the record, never from the client's own run `[V]` (`coffee_drill`) |
| a client's Octa laser and the host's | two actors, one beam: each peer's Octa runs its own `fire()`; the client's blast is dissolved with no request and the host's `ExplosionSpawn` is the one explosion `[V]` (`octa_drill`) |
| a client's roll of the night Octa and the host's | one Octa: the client's roll body is refused at the script gate and the host's roll is the only source `[V]` (`octa_drill` births) |
| a joiner's save-loaded plant and the host's `PlantState` of the same plant | one plant: the state is applied by save key to the copy the load made, and a plant is spawned only where none stands under the key `[?]` |
| a client's plant spawners (the winter bush, the spore, the church's herb) and the host's | one source: each client body is refused at the script gate and the host's plant reaches the client as `PlantState` `[?]` (the plant-state drill's spawner arm) |
| a client's plant tick, a sprinkler's timer, a growth area's tick and the host's | one simulation: the client's bodies are refused, so its copy changes only by the host's state or its own player's edit `[?]` (the plant-state drill's tick and sprinkler arms) |
| a client's lethal hit on a plant and the host's | one break: the client's `impactDamage` is cancelled and the host's break ends the copy `[?]` (the plant-state drill's pine arm) |
| a joiner's save-loaded mound and the host's row of it | the row binds the copy at its exact place bits, then, at the drain-done, the nearest unbound copy of its class within 2 cm with the same grab and name; a row no copy takes is spawned; a copy no row took is swept 100 a tick, unless more than half of the joiner's own would go (the valve) `[V]` (the bury drill's arms `join`, `join_wait` and `sweep`; reds `bury_near_bind_off`, `bury_zero_bind`, `bury_sweep_off`) |
| a client's own mint of a mound (the mounds' BeginPlay, their ticks, the spawner's timer) and the host's mounds | none of a client's exists once its world is announced: the gate cancels the ticks, the timer and the BeginPlay, whose actor is destroyed at the next tick, so the host's rows are the only mounds `[V]` for the ticks and the timer (the client's log says each refusal once a session), `[?]` for a BeginPlay, since no run has made a client mint one |
| a client's own hole from its own dig and the host's hole of its ask | one hole: the client's BeginPlay is cancelled, its class, matType and place are read for the ask and the actor is destroyed; the host's hole reaches it as `HoleBorn` `[V]` (the bury drill's arm `dig_reveal`, red `bury_client_choke_off`) |
| a hole copy's own life span and the host's `HoleGone` | the copy's life is the host's 300 s less the row's age, so a copy ends by itself if a slot's drain was dropped; a `HoleGone` that meets a dead actor is tolerated, and the end of a row refused as expired is not a stranger's `[V]` (`bury_hole_client.cpp:63-67`, `:88-92`, `:101-117`) |
| a client's use of a hole copy and the host's | one verb run: the client's `playerUsedOn` on a copy is cancelled and asked, and the host runs it once with the item's copy in the puppet's hand; the client's item is destroyed only on the host's `Consumed` `[V]` (the hostile drill's `bury_use`, red `bury_judge_off`) |
| a client's own throw of shovel dirt and the host's ball | one ball: the client's `throwShovelItem` is cancelled, the host spawns the ball and the clump family names it, so the client's copy of it arrives as a `PropSpawn` `[V]` (the bury drill's arm `shovel_fill`, red `bury_throw_ask_off`) |

## Needs a probe

- A save-loaded kerfur prop whose class match is ambiguous in a cluster resolves by nearest pose;
  the failure mode with two identical bodies within the match radius has not been staged. `[?]`
- A mound's BeginPlay on a client with no lane copy (the choke's first row, `bury_choke.cpp:66-75`) and a mound that streams out with its level on the host (`bury_host.cpp:336-357`) have not been staged: no run holds either. `[?]`
