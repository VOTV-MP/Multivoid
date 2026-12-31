# Deployables

## Purpose

The tools that leave a persistent actor behind (the grappling hook and rope, the garden hose, the nail
gun, the wall builder), timed explosives, the fishing rod and the physgun, each reverse-engineered with
a design. The hook, the rope, the garden hose, the nails and the walls are built, and a prop a physgun holds is synced ([prop-coasting.md](prop-coasting.md)); the rest are not. A prop a hook drags is the props page's
driven-prop channel ([props.md](props.md)).

## How it works

Their shared shape: the owner keeps its previews, montages and ammo local; a commit becomes an
intent to the host, either the spawn of a persistent actor the host replays through the native
entry point or an action on an existing host-owned prop; the host mirrors the actor down; a late
joiner gets it from the save; a player-attached phase (climbing a hook, a cast) is an extension of
the player's own stream.

Five rules govern a mirror of a deployable, and the first four are the ones a first attempt at
the hook lane did not have in front of it:

- **A deployed actor descends from the save-participating base, so a mirror of one is written
  into the save unless it says otherwise.** The game's save walk asks every object implementing
  the save interface whether to ignore it, and that answer is a plain field on the base class.
  Set it on every mirror, in the deferred window before the spawn finishes. This bites hardest on
  the HOST, which holds mirrors of hooks its clients fired and owns the only save in the session.
- **Transitions are polled, not caught at a spawn hook.** The player's fire path is
  Blueprint-internal, and the player already holds a pointer
  to their own deployed hook. One field read is the whole discovery channel, and it is more
  precise than a class scan: a variant of the hook class is placed by the level and attaches
  itself on every peer, so a scan that adopts by class doubles it.
- **A mirror's Blueprint tick is cancelled, not merely disabled.** The deployed hook's tick reads
  the LOCAL player, so one frame of it on the wrong machine drags the viewer toward somebody
  else's hook. The class registers its tick while it spawns, so a disable can only land after;
  the interceptor on the dispatched body needs no window at all.
- **The actor's own save record is the handover payload.** It already carries both attach keys,
  both component names and the cable length, and the game's own load path resolves them in
  whatever world it lands in. Nothing about an anchor needs a format of ours.
- **The physics constraint exists on the host and nowhere else.** The deployed hook's tie is a
  PhysX constraint the game builds on whichever machine runs its attach verbs, and a constraint
  pulling a host-owned prop on a client is that client moving shared state the host never sees.
  So a client breaks every tie a hook builds on it, in the frame that built it (a post watch on `makeAttachments`, `[V]` on the rig: `hookdrag` on `72742a09`, every role),
  and the host builds a client's hook its real tie on the mirror it holds of that hook, against
  that client's puppet, from the bite the owner's state names. The client's own hook keeps its
  pull on the client's own player, which is a velocity write in the tick and not the constraint;
  its head still rides what it bit. Two players hooking one prop is then two host constraints on
  one host body, which is what single-player physics would do (`coop/items/hook_constraint`).

An anchored hook is taken back with the use key, as the game has it: the player's look takes one of its two spheres,
which the game leaves query-only, the pop-up offers the hook's one action, and `hook_C::actionOptionIndex` drops a hook
item at the player, puts it in the inventory and destroys the hook. A client's copy of an anchored hook -- the mirror
`HookAnchored` built, or the hook a joiner's save loaded -- keeps that collision, so the look takes it (the mirror's
was switched off before, and no client got the pop-up), but its pickup is refused there and asked of the host by the
hook's save key (`HookRetrieve`). The host takes its hook away without a drop when either end is within 200 uu of the
sender's puppet, with the authority's pads, and tells every client the hook is gone, naming the taker; the taker's
copy then runs the game's own pickup, so the item lands in that player's inventory, or at its feet when the inventory
is full, and every other copy goes. Any other end of a hook on the host -- the host player's own
pickup, a lifespan, its anchor prop's destroy -- is heard at the engine's end of play (`coop/element/death_seam`, the
save key read as the hook goes) and told the same way, with no taker: a copy a joiner's save loaded has no other word
that the hook went `[?]`. A refused request is answered to its sender alone and the
copy stays; a client asks once per hook until the host's word for it comes, then may press again
(`coop/items/hook_retrieve`). A joiner's save is a photograph and the word is not sent to a slot before its world-ready,
so from each save's cut to that slot's connect replay the host keeps the key of every hook that ends, and names each
gone to that slot alone, as the join's removes do for props (`join_window_baseline`). `[V]` on the rig (`coop/dev/hook_retrieve_drill`): a client takes
a mirror and a save-loaded copy, and the host takes its hook while the client holds each kind of copy; the reds fail,
`nocollision` with no pose of the aim fan putting the client's look on its copy, the reported symptom, and
`clientruns` in the press's own tick, with nothing asked of the host while the copy and an item are already there.

A garden hose (`coop/world/ground_hose_sync`) is laid on one peer: the coil used on a faucet spawns a
`groundHose_C` there, and until the coil finishes it the hose's tick lays a point wherever that peer's own
player walks. So only a finished hose crosses, as its own save record: its points and the keys of its
faucet and sprinkler. The game announces what changes a finished hose, and the lane polls none of it: the hose's
`finish`, `detachSprinkler` and, from a faucet's pickup, `gen` are watched through the script gate, and its
end is the engine's end of play `[?]` until the rig proof; the one poll is a client's state whose faucet or
sprinkler is not bound there yet, since no seam names that moment (the object index's listeners tell a birth, not the
key written after it; the prop key index holds props, not the faucet; the appliance channel's callback runs on every
hub pass). The host sends each hose an announcement names and
its key when it goes; a client lays the record on its copy, makes the copy when it has none, and ties it to its own
faucet and sprinkler of those keys, so the faucet's water, which the appliance lane already shares, runs
its sprinkler there too. A hose a client lays, re-lays, cuts from its sprinkler or takes up goes to the host
as a route or a removal; the host judges it (`coop/world/ground_hose_judge`: the sender by the hose's end or, for a removal,
within 8 m of it; a faucet of its world that holds no other hose, and the same one a re-lay already holds, a free
key, a first point at the faucet's connector, a last point within 50 cm of the sprinkler it names, steps of at most
4 m, at most 512 points a route (the game has no bound: ours), at most 16 hoses a sender and 64 in all, the
hoses of a client that left staying in the 64) `[?]` and lays a record it builds from the checked points and keys, or
takes up its own, and its state answers; a route that names no faucet is judged only for a hose the host holds, the
faucet's pickup. A refusal is counted by reason and answered with the host's hose of that key as an answer, which the
client lays whatever it sent since (or a gone), the answers charged to the sender's reply budget by their chunks. A
joiner is sent the host's hoses alone at its ready edge, and a gone for each hose its save held that the host has taken up since:
the host keeps the keys of the standing hoses when each save is cut (`join_capture`), and a broadcast with no
world-ready client sends none and retries none, so the set is the one way a change in the join window reaches the joiner. A client that changed a hose drops an ordinary host state older than its
change until the host's answer comes. The hose's `getData` keeps the key of a sprinkler cut since, so the lane's record
names an end that is not tied now as `None` `[?]`. The drill (`harness/autotest/autotest_ground_hose.cpp`) `[?]` until
its rig proof decides each leg by the lane's own counts and never by a clock, in seven arms: green (a hose from each
peer laid by its record, the host's faucets running the sprinkler on both, the client's cut, and its taking up of the
host's hose, which the host must do and tell); red_state and red_intent (the lane sends no state, or no intent);
forge (the host's hose far from both players; a client's four forged routes, each refused by its own reason, answered
and none laid, one of them a route past the cap; then the client's re-lay of its copy of the host's hose, refused and
answered, its copy the host's again) with red_judge (the host's judge off); join (the host, between the cut of a returning client's save and
its ready edge, takes up the hose the save carries and lays a new one; the rejoined client must be laid the new hose, tied,
and told the first gone) with red_join (the set is withheld).

A guest's own tool never builds on its machine. The wall builder's `addWall`, and the `nailNail` or `attach` of a nail
the guest's hand nail, pin, nailgun or hammer has just spawned (told by the calling object, so the nails an event makes are
left alone), are cancelled at the script gate and asked of the host (`coop/building/build_place`). The host checks that the
sender lives, is in reach and holds the tool, or put it away in the last ten seconds, since a nailgun's nail lands later;
it takes what the piece is made of from the tool's class, a hand nail's kind with it, while which nail a nailgun or a
hammer drives is the guest's word, one of the game's nail classes. It makes the piece with the game's own bodies, and
tells it to everyone as any piece of its own. A refused hand, gun or hammer nail, one that struck nothing or one
in a thing that a hand holds among them, comes back to the sender's inventory with a line, and the host drops no loose nail
[?]; a thing a guest has set moving, as its nailgun's own shot does, becomes the host's with the nail in it. A wallfixer's stroke and the builder's run and press on an
unfinished wall are the same ask on a standing piece (`coop/building/wall_act`, a family of the prop acts). `[V]` on the
rig by `build_place_drill`.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a deployed hook, while its thrower still holds it | that peer | keyed by (slot, sequence); the others render a parked mirror |
| a deployed hook once both ends are anchored | the host | the thrower hands over the hook's own save record; it is a save actor from then on |
| a hook's tie, the physics constraint | the host | a client breaks every tie a hook builds on it; the host builds a client's tie on its mirror of that hook |
| an anchored hook taken back with the use key | the host | a client's pickup is asked of the host by the hook's save key; the taker's copy runs the game's pickup once the host has taken its hook away |
| a garden hose being laid | the peer whose player lays it | not sent until it is finished |
| a wall or a nail, whoever built it | the host | a guest's tool asks; the host makes the piece and its state reaches every peer (`BuildingState`) |
| a finished garden hose, its points and its two ends | the host | the hose's own save record; a client's change is a route the host checks |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `HookState` | the owner to all, relayed | a hook that still belongs to the player who fired it, keyed by (slot, sequence); create-or-update, re-sent on a slow keepalive |
| `HookDestroy` | the owner to all, or the host for a leaver | that hook is gone |
| `HookAnchorCommit` | a client to the host | the anchored hook's own save record, chunked |
| `HookAnchored` | the host to all | an anchored hook exists, as the same record |
| `HookRetrieve` | a client to the host (op 0); the host to all (op 1) | an anchored hook's save key: a client's pickup of it; or that it is gone, however it ended, and whose pickup it was |
| `BuildPlaceAsk` | a client to the host | a wall or a nail its own tool placed: the verb, the place, the wall's shape or which nail |
| `BuildPlaceRefused` | the host to that client | why its ask made nothing, and the ask's verb and nail |
| `LightString` | the host to all, and the whole set to a joiner at its world-ready | a hung string of lights: its key, points and whether it has no light; one that is gone and whose ask ended it; the ends of a joiner's set; a key alone; a refused take; chunked |
| `LightStringAsk` | a client to the host | a string its player hung, or the key of one to take down; chunked |
| `GroundHoseState` | the host to all | a finished hose's own record, or its key when it went; chunked |
| `GroundHoseIntent` | a client to the host | a hose its player finished or changed, as its record, or took up; chunked |

## Late join

A hook its thrower still owns reaches a joiner on its keepalive. An anchored hook is a save actor
of the host's and arrives with the save, and the game's own load re-resolves both of its attach
keys in the joiner's world, and its pickup goes through the host like any other copy's. A garden hose arrives with the save and again from the host at the ready edge,
which re-ties it in the joiner's world and carries what changed after the save was taken. A hung string of lights arrives
with the save and again in the host's set at the ready edge. The deployables that are not built reach a joiner only through
the save.

## Known limits

| Limit | Evidence |
|---|---|
| The deployables other than the hook, the rope, the garden hose, the string of lights, the nails and the walls (explosives, fishing rod) are not synced | `[V]` no lane under `coop/props` catches them |
| A guest that leaves between hanging a string of lights and the host's answer may keep or lose one item | `[?]` `coop/world/light_string_client` |
| A string of lights of more than 4504 points is not sent: a joiner keeps its save's copy of it, and one hung while guests are connected reaches none of them | `[?]` `coop/world/light_string_sync` |
| A stroke of concrete the host refuses goes back into its tool while that tool is held or in the inventory, and else is lost [?]; which nail a nailgun or a hammer spends is the guest's word, and a cheat wallfixer changes no wall on a guest | `[V]` `coop/building/build_place`, `coop/building/wall_act` |
| A hook whose save key the wire cannot carry (over 31 characters), or that has none, is not taken on a client: the press is refused there. The lane's hooks carry 23; the game's own keys and the level's hook were not measured | `[?]` `coop/items/hook_retrieve` |
| A garden hose reaches the others only once it is finished: while one player lays it, the others see the faucet without it. A sprinkler a hose ties is made static by the coil on the laying peer only | `[V]` `coop/world/ground_hose_sync` sends no laying hose; `prop_sprinkler_C`'s `connectHose` calls `setPropProps`, which the lane does not replay |
| The drill lays hoses by their records and runs the cut by the hose's own `detachSprinkler`; a hose walked out with a coil, and a cut by grabbing the sprinkler, are not driven on the rig | `[?]` `harness/autotest/autotest_ground_hose.cpp` |
| A client's hook into the ATV ties the host's ATV against the client's puppet; whether the ATV lane's corrector carries that pull back to the client's copy is not measured | `[?]` `coop/items/hook_constraint` ties any keyed actor the bite resolves; `coop/interactables/atv_sync` corrects rather than parks |

## The string of lights

A hung string (`xmaslight_C`) is made point by point by the item in a player's hand, and from its finish on it is a save
actor that never changes. The host owns every finished string (`coop/world/light_string_sync`), and each stands on every peer
under one save key. A guest that hangs one asks the host, with its points and whether it has lights. The host takes a string
of 2 to 128 points, each step at most 520 cm, hung from an unspent hold of that item, its nearest point within 30 m of the
player, up to 32 standing strings of one player and 256 in all; it builds its own and sends it to everybody. A guest's take is
asked too: its copy stands until the host answers, and a granted take gives that player the item; a refused hanging gives back
the item it was hung from. A joiner is sent the whole set at its world-ready, builds what its save lacks and drops a string
the set does not name. With no guest the strings are the game's own. `[V]` with one guest (`light_string_drill`).

## Code map

| Concept | Files |
|---|---|
| the owner's stream, the mirrors and the brain park | `coop/items/hook_sync` |
| the anchor handoff | `coop/items/hook_anchor` |
| the tie, host-only | `coop/items/hook_constraint` |
| the props a tie claims for the driven-prop channel | `coop/items/hook_prop_claim` |
| an anchored hook taken back with the use key | `coop/items/hook_retrieve` |
| a guest's walls and nails | `coop/building/build_place`; a guest's act on a standing wall `coop/building/wall_act` |
| the garden hose lane | `coop/world/ground_hose_sync`; the hose, its faucet and sprinkler `ue_wrap/actors/ground_hose` |
| the hung string of lights | `coop/world/light_string_sync`; the string itself `ue_wrap/actors/light_string` |

A garbage gun's clump, made by a client's game, would be that machine's alone. While a client's gun is used its own clump's
birth is refused, and the camera's place and forward are asked of the host (GarbageShot, `coop/props/garbage_gun_sync`),
which judges the gun in that player's hand and makes the clump as the gun does; the clump, and the chip pile it lands as,
cross as the host's. The host's own shot is the game's. The drill `coop/dev/garbage_gun_drill` (`garbage_gun_drill=fire`),
with its reds, is the proof, not run yet `[?]`.
