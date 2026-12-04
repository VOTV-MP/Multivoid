# Deployables

## Purpose

The tools that leave a persistent actor behind (the grappling hook and rope, the garden hose, the nail
gun, the wall builder), timed explosives, the fishing rod and the physgun, each reverse-engineered with
a design. The hook, the rope and the garden hose are built; the rest are not. A prop a hook drags is the props page's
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
is full, and every other copy goes. The host player's own pickup runs the game's and is told the same way: a copy a
joiner's save loaded has no other word that the hook went. A refused request is answered to its sender alone and the
copy stays; a client asks once per hook until the host's word for it comes, then may press again
(`coop/items/hook_retrieve`). A joiner's save is a photograph and the word is not sent to a slot before its world-ready,
so the host keeps the keys of the anchored hooks standing when each save is cut and, in that slot's connect replay, names
gone to it alone each one it has released, as the join's removes do for props (`join_window_baseline`). `[V]` on the rig (`coop/dev/hook_retrieve_drill`): a client takes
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

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a deployed hook, while its thrower still holds it | that peer | keyed by (slot, sequence); the others render a parked mirror |
| a deployed hook once both ends are anchored | the host | the thrower hands over the hook's own save record; it is a save actor from then on |
| a hook's tie, the physics constraint | the host | a client breaks every tie a hook builds on it; the host builds a client's tie on its mirror of that hook |
| an anchored hook taken back with the use key | the host | a client's pickup is asked of the host by the hook's save key; the taker's copy runs the game's pickup once the host has taken its hook away |
| a garden hose being laid | the peer whose player lays it | not sent until it is finished |
| a finished garden hose, its points and its two ends | the host | the hose's own save record; a client's change is a route the host checks |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `HookState` | the owner to all, relayed | a hook that still belongs to the player who fired it, keyed by (slot, sequence); create-or-update, re-sent on a slow keepalive |
| `HookDestroy` | the owner to all, or the host for a leaver | that hook is gone |
| `HookAnchorCommit` | a client to the host | the anchored hook's own save record, chunked |
| `HookAnchored` | the host to all | an anchored hook exists, as the same record |
| `HookRetrieve` | a client to the host (op 0); the host to all (op 1) | an anchored hook's save key: a client's pickup of it; or that it is gone, and whose pickup it was |
| `GroundHoseState` | the host to all | a finished hose's own record, or its key when it went; chunked |
| `GroundHoseIntent` | a client to the host | a hose its player finished or changed, as its record, or took up; chunked |

## Late join

A hook its thrower still owns reaches a joiner on its keepalive. An anchored hook is a save actor
of the host's and arrives with the save, and the game's own load re-resolves both of its attach
keys in the joiner's world, and its pickup goes through the host like any other copy's. A garden hose arrives with the save and again from the host at the ready edge,
which re-ties it in the joiner's world and carries what changed after the save was taken. The deployables that are not
built reach a joiner only through the save.

## Known limits

| Limit | Evidence |
|---|---|
| The deployables other than the hook, the rope and the garden hose (nail gun, wall builder, explosives, fishing rod, physgun) are not synced; a nail or a wall placed by one peer reaches the others only through the save at their next join | `[V]` no lane under `coop/props` catches them |
| A hook whose save key the wire cannot carry (over 31 characters), or that has none, is not taken on a client: the press is refused there. The lane's hooks carry 23; the game's own keys and the level's hook were not measured | `[?]` `coop/items/hook_retrieve` |
| The timed explosives and the fishing rod are not synced | `[V]` no lane carries them |
| A garden hose reaches the others only once it is finished: while one player lays it, the others see the faucet without it. A sprinkler a hose ties is made static by the coil on the laying peer only | `[V]` `coop/world/ground_hose_sync` sends no laying hose; `prop_sprinkler_C`'s `connectHose` calls `setPropProps`, which the lane does not replay |
| The drill lays hoses by their records and runs the cut by the hose's own `detachSprinkler`; a hose walked out with a coil, and a cut by grabbing the sprinkler, are not driven on the rig | `[?]` `harness/autotest/autotest_ground_hose.cpp` |
| A client's hook into the ATV ties the host's ATV against the client's puppet; whether the ATV lane's corrector carries that pull back to the client's copy is not measured | `[?]` `coop/items/hook_constraint` ties any keyed actor the bite resolves; `coop/interactables/atv_sync` corrects rather than parks |

## Code map

| Concept | Files |
|---|---|
| the owner's stream, the mirrors and the brain park | `coop/items/hook_sync` |
| the anchor handoff | `coop/items/hook_anchor` |
| the tie, host-only | `coop/items/hook_constraint` |
| the props a tie claims for the driven-prop channel | `coop/items/hook_prop_claim` |
| an anchored hook taken back with the use key | `coop/items/hook_retrieve` |
| the garden hose lane | `coop/world/ground_hose_sync`; the hose, its faucet and sprinkler `ue_wrap/actors/ground_hose` |

## What a client's verb on a shared prop makes

A prop's Blueprint verbs spawn what they make where they run: a log's break its halves, a bait box's open its baits, a
cookie tray's take its cookies and empty tray, a vein's mining its ore, a mushroom's cut its slices, an empty bottle's fill
from a gas can its gas bottle, a burger's grab its food. Run on a client, the prop's own end crossed (the destroy seam) but
what it made stood on that client alone. Now, while a client's own call of one of these verbs on a shared prop runs
(`broken`, `damageByPlayer`, `actionOptionIndex`, `playerUsedOn`, `slice`, `gascanFuel`, `playerGrabbed`; a scope mark on
the body, `coop/props/verb_birth`), a prop born in it goes to the host with its record as a torn sheet does, and the host
makes it for everyone. A granted act's replay is not one of them: its result is the act lane's. A dirty jar's wash in water
runs on every copy, so a client refuses it and the host's clean jar crosses. `[V]` (`coop/dev/entity_probe`, `groupv`, three
peers): slot 1's break of a log left its two halves, its open of a bait box four baits, and its take of a cookie tray fifteen
cookies and the empty tray, each made by the host and seen by the second client.

## Subclasses the lanes take as their parents

Several lanes named their classes exactly and missed the store's and the world's data-only kinds of them. Now they take a
class and its descendants: the prop verb lane (`coop/props/prop_verb_sync`: the store pizzas and the boxless ones, the runes,
the Arir and argem kinds, the bee nest; its host sweep walks the kinds, and a hidden argem's reveal is part of its state), the
used-on family (the mop bucket is a water bucket), the EX spawn catch (the bee nest's swarms) and the explosion source (the
sticky pipe bomb is a pipe bomb). `[V]` (`groupk`, three peers): slot 1's lid of a store pizza, grab of a rune kind and flour
on a mop bucket were the host's; a hidden argem's reveal showed on slot 1.

## More of a client's uses that are the host's

A safe a client cracks or hacks opens on the host: its `opened`, which spawns the safe's objects, is asked of the host
(`PropVerbAsk` op 25), whose copy unlocks and opens once. An Arg2's shrimp hit, which grows it and at last lays an egg, ran
on whichever copy the shrimp struck; a client refuses it, and the sweep names its `size`. A honey jar eaten in the world
leaves its clean jar, which now goes to the host as a torn sheet does. The Erie gun's plushes, the fish gun's fish and the
comet rifle's comet are a player's births, as a fun gun's are (`coop/props/prop_spawn_authoring`). The oil lamp is a switch
like the desk lamp (`coop/props/prop_switch_sync`), and the sweep names its fuel so a client's copy lights. The sweep
names a wire switch's state (`active`), the host's circuit's. A
popcorn bag's pops in a microwave are the host's (a client refuses its `microwave`), and the time clock's slow or fast world
is refused on a client. A pumpkin pie's slice and a shrimp plate's shrimp run on the taker's machine, and the fall of the
count is asked of the host (op 26), whose sweep names `piecesLeft` and `shrimps`. `[V]` (`coop/dev/entity_probe`, `groupw`
and `groupy`, three peers): slot 1's opening of its safe was the host's; a host Arg2's size reached slot 1; slot 1's honey jar
left its clean jar on the host; slot 1's slice of a pie and shrimp each moved the host's copy. Not carried:
a plank (`customPlank_C`) has no key, so planks are not synced at all, nor a saw's cut of one.
A Lambert heals the player of each machine whose own body stands at it, not every player whenever anyone does (its
`healing` read any pawn, a puppet too). A table clock's alarm (its hour, minute and switch, and a stop of its ringing) set on
a client goes to the host (op 27), whose sweep names it to every player; its ringing starts on every copy at the shared
time. `[V]` (`groupz`, three peers): slot 1's alarm at 7:30 reached the host and the second client.
An IGP and a gravity gun in a running microwave (a blast, a charge into a soft physgun) and a gray boar's drive and punch
ran on every copy; a client refuses each, and the host's blast, conversion, pose and hits cross. A spooky pumpkin's take is
asked of the host (op 28), whose copy counts it on the Halloween master. `[V]` (`groupj`, three peers): the boar stood at the
host's place on slot 1; slot 1's pumpkin take ran on the host.
A soft physgun in the world is the host's to tick and charge; one in a player's hand turns into a gravity gun there, and
that gun is the player's birth (the hand-tool frame of `coop/props/prop_spawn_authoring`). `[V]` (`physgun`, three peers):
slot 1's charge of a world soft physgun was refused; its soft physgun in hand became one gravity gun on every peer.

A Firetank's gas tank fills a held gas can from its `fuel`. A client's fill runs on its own copy and the fuel it took is
asked of the host (op 29), whose sweep names the tank's fuel to every peer (kind 36). `[V]` (`states`, three peers): slot 1
took 100 of the host's 500 and every copy held 400.
A cookinator's shot at a shared cooking food is asked of the host (op 30), whose copy cooks it, so the cooked food is the
host's birth. A server breaker's break of a server box is asked of the host on the server lane (a `ServerRepair` with its
break flag), which breaks its box within reach. `[V]` (`tools2`, three peers): the patty cooked and box 23 broke on every
peer.

An Ariral gamer yogurt's open (its first action 4, which rolls its cap) and its eats are asked of the host (ops 33 and 26),
whose sweep names its open, cap and uses (kind 38). A librarian candle's light is asked of the host (op 31), whose sweep
names whether it burns and its seconds (kind 37). The car keys' alarm sounds the ATV on the presser's machine and is asked
of the host (op 32), which sounds its own and has every other peer sound theirs (EventCue 144). A gas bottle's spill is
the spill lane's (`coop/world/spill_sync`). `[V]` (`misc`, three peers): each crossed to every peer.
A zero-g gun's and a disintegrator's shot add a component to the physics prop they hit (`comp_zerog_C`, ten seconds
afloat; `comp_disintegrate_C`, a dissolve along the shooter's forward and the prop's end). A client's own component on a
shared prop is removed when its shot returns and asked of the host (ops 34, 35), which adds the gun's component to its copy
within 50 m, so the float and the end cross as the host's pose and destroy. `[V]` (`guns`, three peers): the box slot 1
shot rose on the host and on slot 1's copy; the box it disintegrated ended on every peer.
A TV remote presses the prop it is linked to from anywhere: its right use runs that prop's own action, which goes to the
host through the prop's lane. The switch and verb lanes judge such an ask without their reach when the sender holds a
remote (the hand lane's word). `[V]` (`remote`, three peers): slot 1's remote switched a desk lamp on from 10 m, past the
switch lane's 6 m, on every peer.
A disc box's sticks (`discs`, a list of their kinds, at most 20) are the host's. A client's take (action 7) and put run on
its copy, the taken stick crossing as its birth, and the list's change is asked of the host (ops 36, 37), whose sweep
names the whole list (kind 39). `[V]` (`discs`, three peers): slot 1's put and take changed the host's list, and the
second client took it.
A bunny egg's last bite (`eaten`) starts the easter bunny's anger (a `bunnySpawner_C`, if none runs). A client's is refused
on its machine and asked of the host (op 38), whose spawner mints the angry bunny and the bunny its lasers, world actors
every peer mirrors (both in `kExSpawnSources`); the bunny hunts the host's player. `[V]` (`bunny`, three peers): slot 1's
four bites started the host's spawner, and the bunny and its lasers stood on both clients.
A custom plank (`customPlank_C`) is an Aprop_C whose construction never mints a Key, so no plank crossed, the saw's halves
included. It now takes a synthetic Key at its birth (`coop/props/prop_synth_key`), on the host and for a client's own cut,
so a plank crosses keyed with its scale, and a saw's cut ends the plank and leaves its halves on every peer. `[V]`
(`plank`, three peers): slot 1's cut of the host's plank left two half-length planks on the host and both clients.
