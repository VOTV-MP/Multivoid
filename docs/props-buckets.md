# Buckets and cement bags

A world bucket's water, a concrete bucket's concrete and a cement bag's units are the host's on every peer, and a client's verbs
on them are asked of the host. The identity, birth and drop of the props themselves are on [props.md](props.md).

## What the game does

A water bucket (`prop_bucket_C`, and the base's mop bucket `prop_bucket_mop_C`, a bucket with nothing of its own) holds
`height` of water up to `maxHeight`, with `soap` and a brewing `alcoholP` that turns `alcohol` on at 1. Its tick eases
`height_interp` toward `height` and redraws the water; tipped, it pours; under water, it fills. A held soap adds its amount
to `soap`, a sponge dipped takes 2 cm of water or one soap, a clean jar takes a part of a brewed bucket's water. A cement bag
on a bucket with water makes it (`lib.replaceProp`) a concrete bucket (`prop_concreteBucket_C`) of
round(`height` / `maxHeight` * 20) `units`; a trowel takes one unit, the last turns the bucket back into a water bucket, and 600 s
dry it. A bag gives or takes one unit of another bag. Before the lane, each peer ran all of it on its own copies.

## Who owns what

- The host owns a world water bucket's `height`, `soap`, `alcohol`, `alcoholP` and `alcReady`, a concrete bucket's `units`,
  `dry` and `dryTimer`, and a world bag's `units`. A held item is its holder's own and reaches the host in its drop's record.
- A client's water bucket copy runs its own tick, for the water's look. At the tick's entry the host's last row is written
  into it (`coop/props/bucket_pin`), so what the copy's own code changed since lasts at most one tick and the water drawn is
  the host's. A client's concrete bucket copy never runs its tick, and no peer's copy runs `deleteAlc`, which destroys the bread
  and sugar of a brew: the host's own brew destroys them and the destroy lane relays it.
- A copy is a peer's by one rule (`coop/props/mirror_gate`): on a client every world copy but the one in the local hand, on
  the host the copy shown in a client's hand.

## The rows

`BucketState` carries up to ten rows of 20 bytes: the element id, the type (plain, concrete, bag), flags (`alcohol`,
`alcReady`, `dry`), a count (soap or units), a level (the water), a progress (the brew or the drying clock) and a per-element
`seq`. The host reads an element after its own tick (a water or concrete bucket), after a bag's transfer, and when it applies a
family; it sends a row when a field moved past a row's worth (bools, counts and the water exactly, the brew by 0.01, the
drying clock by 5 s), at most ten rows a second for one element, carrying the latest values. A row for a copy not yet bound waits
for its bind and is applied at the bind, unless a newer row has been applied since; it and every other per-element record
end with the element, at the engine's announcement of its end `[?]`. A joiner is sent every element at its world-ready, each row
numbered with the element's next `seq` like any other, bar one whose drop record is still in flight. A client keeps a row only when every number is finite and in its class's range, and
refuses a message whose length, row count or padding is wrong.

## A client's verbs

Six families of `PropActRequest` (`coop/props/prop_act_bucket*`; the registry is `coop/props/prop_act_families`):

| Byte | Verb | The host's judge | The host's apply at the commit |
|---|---|---|---|
| 6 | a held soap on a bucket without alcohol | the held class, the amount 0 to 10 | `soap` plus the amount, the soap's use spent |
| 7 | a clean jar on a brewed bucket | the held jar, alcohol and more than a third of the water | the water down by `maxHeight` / 2.4, the jar's use spent |
| 8 | a held sponge dipped | water above 10 cm, the branch (soap or water) equals the host's | one soap, or 2 cm of water |
| 9 | a held cement bag on a bucket | `canConcrete`, the units the water makes equal the client's | a concrete bucket of that many units replaces the bucket |
| 10 | a held trowel in a concrete bucket | the concrete is not dry | `takeConcrete` on the host's copy |
| 11 | a unit between the held bag and a world bag | the world bag can give or take | the world bag's units, one more or less |

A client's watch lets the game refuse where the Blueprint would refuse or do nothing; otherwise it announces the hold, asks and
cancels. A grant reserves the target for the sender until its commit; the client replays its half (the game's own verb, or for
9, 10 and 11 a spend of the held item) and commits 0 or 1. At 1 the host reads the judge's condition again and writes the
recorded value; when its own player or tick changed the target in the round trip the apply is counted, not written, and the
asker's copy gets the host's row, sent to the asker alone. At 0 the asker's copy gets the host's row. A verb the client cannot
form from what it reads (the copy, the hold, the amount) is cancelled and said once, never run unasked on the shared copy. The
host keeps the held cement bag's units from the take (the destroy of the world copy it was taken from, claimed by the hold that
follows it); the mix and transfer judges refuse what the count cannot pay, and a new hold or the peer leaving empties the
count `[?]`. A trowel's take is the game's own rule. The host's own player's verb on a target a client has reserved is
cancelled for that round trip.

## A treasure chest and a bee box

A treasure chest (`prop_treasureChest_C`) takes its key when the key touches it, opens on action 4 once it has it, and
gives 5000 points on action 7 while it holds its gold. A bee box (`prop_beebox_C`) takes bees from a held `bhive`,
fills with honey by its own random rolls each tick while it has bees, and gives a jar of honey for an empty jar when
full. Each ran on the machine that did it, so every player's chest and hive stood apart, and a client's gold gave it no
points, since the host's balance is the shared one. Now (`coop/props/prop_verb_sync`):

- **Client:** its chest's open and gold go to the host (`PropVerbAsk`), and it shows the gold's hint itself. The key's
  touch and the hive's honey rolls are refused. Its own bees and honey run on its copy (the jar or bees leave its hand,
  the honey jar goes to its inventory) and are told to the host.
- **Host:** checks each ask (the prop, the sender within 4 m, three a second, the prop's own state) and opens its chest
  or takes its gold (adding the points to the shared balance), or puts bees in or empties its hive. It sends each one's
  state (`PropVerbState`) when it changes and to a joiner, and a client writes it, redraws and plays the lid's opening.
  A client's honey collection angers the host's hive, which sends its wasp swarm for a minute; the swarm is a world actor
  every peer mirrors, and the collector's own is refused as every client's is.

`[V]` (`coop/dev/entity_probe`, `chive`, three peers, the drill giving the host's chest its key and gold and filling
its hive): slot 1 opened the chest and took its gold, and the host's chest opened and the points went from 5200 to
10200 on the host and slot 1. Slot 1's bees and its honey reached the host's hive, and the host's filled hive showed on
slot 1. The client that joined later found the chest open without its gold and the hive emptied. One wasp swarm stood
on every peer after slot 1's collection.

## A pizza and a food's slice

A pizza (`prop_pizza_C`) flips its box's `open` on action 10 or 11 and plays the lid, and on action 4, while open, feeds
the player and takes a slice off its `health`, redrawing the slices and ending in `pizzaEaten` at none. A kitchen
knife's left use calls `slice` on the food it hits, which spawns what the food cuts into (a raw steak's four patties, a
carrot's piece and seed) and destroys the food. Both ran on the machine that did them: a client's pizza stood open and
eaten on that client alone, and a client's slice destroyed the food for everyone (its destroy crossed) while the pieces
stood on that client alone. Now, on the same lane:

- **Pizza:** a client's lid and bite run on its copy (the bite feeds its own player) and are told to the host, which
  plays the lid or takes the slice on its own copy and names the pizza (its lid and slices) to every player.
- **Slice:** a client's slice of a keyed food is refused on its copy and asked of the host, which runs `slice` on its
  own copy: the pieces are host-born and reach every player, and the food's end is the host's destroy. The watch sits on
  each class that declares its own `slice` (the cooking food, the raw steak, the carrot, the fish, the cheese wedge, both
  cooked potatoes and the blood gib); a class beneath one runs its parent's.

`[V]` (`coop/dev/entity_probe`, `tools`, three peers): slot 1 opened a pizza and ate two slices, and the host and slot 2
read it open with 4 of 6 left; slot 1's knife on a raw steak and a carrot made four patties and the carrot's piece on
the host, which slot 2 also showed.

## A spatula's flip

A spatula's (`prop_spatula_C`) right use, `playerHandUse_RMB`, traces from the player and pushes the body it hits up and
spins it along the player's facing. A client's push moved only its copy of the body; the host's stood still, and the
host's drive put the client's copy back. Now a client's flip of a keyed body is refused on its copy and asked of the
host, which gives its own body the same push (300 cm/s up, a spin about the asking player's facing): the host's drive
carries the body's flight to every player.

`[V]` (`coop/dev/entity_probe`, `tools`, three peers): slot 1 flipped a can; the host took the ask, drove the can's
flight and rested it 15 cm higher, and slot 2 was handed the new place.

## A held item used on a world prop that turns it into another

A baking tray used with cookie dough in the hand becomes a tray of raw cookies (the library's `replaceProp`), a bread mold
used with a dough ball becomes a filled mold, and a meatball used with fries makes a streamer bait beside it (each the
game's `playerUsedOn`). A client's result was born on that client alone, since no player spawn verb authored it, while the
tray's and the mold's end crossed: everyone else lost the item. Now a client's use is cancelled and asked of the host as a
prop_act family (`UsedOn`, `coop/props/prop_act_usedon`): the host checks the hand holds the right item and grants; the
client's replay destroys its own held item, as the game's verb does, and commits; the host spends the hold and makes the
result on its copy (the library's replace for the tray, the gamemode's own spawn by row name for the mold and the meatball),
so the result and the old prop's end reach every player.

`[V]` (`coop/dev/entity_probe`, `usedon`, three peers): slot 1's cookie dough, dough ball and fries on the host's tray, mold
and meatball made a cookie tray, a filled mold and a streamer bait on the host; slot 1 showed the same three, the originals
gone, and slot 2 was sent the cookie tray.

## What a wasp nest, the wend skull and a bomb bottle mint

A wasp nest's `hitted` wakes it (its swarm cloud and buzz) and loops minting `waspSwarm_C` swarms while player 0 is
near; the wend skull's `ignite` (and a 10% roll in the microwave) mints a `wendigoDreamer_C` and ten `wendussy_C`;
a bomb bottle's `broken` mints two ground fires (`fire_C`). Each was minted on the machine that did it. Now the host's
are the only ones: a client refuses the nest's `hitted`, the skull's `microwave` and the bottle's `broken`
(`coop/world/spawn_authority`; the skull's `ignite` is already the fire lane's), the three classes are sources of the
EX spawn catch narrowed to these outputs, so the host's cross as world-actor mirrors, and a woken nest is named to
every client on the prop verb lane (`coop/props/prop_verb_sync`), which shows its cloud and buzz. Not yet carried: a
nest still mints only while the host's player is near, and the swarms and the wendigo chase the host's player (left
for the Entity sync audit); a mirrored ground fire has its default size.

`[V]` (`coop/dev/entity_probe`, `spawns`, three peers): the host woke a nest, lit the skull and broke the bottle. Both
clients showed the nest woken and its swarms, the wendigo and its ten, and the four ground fires, which went out with
the host's; slot 1's own `hitted` on its copy was refused.

## The arir crate

An arir crate (`prop_arirContainer_v2_C`) sparks, jerks player 0's view, drops what its user holds and punches them at
every use, and at its first use (`alarm`) sends the treehouse's tank shooter or mints an Ariral slapper 100 m off and
sounds its alarm for 10 s. A client's first use now marks its copy alarmed, so its own use runs only its sparks, its jerk
of its own player's view and its punch, and asks the host (`PropVerbAsk`); the host runs the alarm's part of the use
without its player's parts, its slapper crosses as an NPC (the crate is also a source row of the EX spawn catch, for
the host's own use), and the alarm is named on the prop verb lane, which sounds it on every client.

`[V]` (`coop/dev/entity_probe`, `arir`, three peers): slot 1's first use of a crate made the host mint a slapper,
which reached slot 1, and the alarm sounded on all three and ended 10 s later.

## An arir lamp, a rune, a dodecahedron and a mature puffball

Each of these changed on the machine that worked it alone. Now:

- **An arir lamp** (`prop_arirLamp_C`): a client's switch (action 4) is an ask the host switches on its own copy, and
  its `opened` is named on the prop verb lane, which slides every client's copy open or shut.
- **A rune** (`prop_rune_C`): a client's grab is an ask the host runs on its copy, so the host's rune (and the altar
  that listens to its `grabbed`) is the only one that answers, and its `active` is named to every client, which puts its
  lights out.
- **A dodecahedron** (`prop_dodec_C`): its anger is fire damage, which only the host decides, so the host's wakes; its
  `isactive` is named to every client, which shows its glow (its lift and shots stay the host's).
- **A mature puffball** (`prop_puffballMature_C`): a client refuses its own timed burst (`attemptExplode`) and its
  burst's begin play; the host's burst (`puffballExplosion_C`) and the spores it throws (`mushroomSpore_C`) cross on the
  world-actor lane, as source rows of the EX spawn catch.

`[V]` (`coop/dev/entity_probe`, `batch3`, three peers): slot 1 switched the lamp, which opened on all three, and grabbed
the rune, which the host took; the host's angered dodecahedron woke on both clients, and its puffball's burst and two
spores reached both, whose own burst begin play was refused.

## An obelisk, a vaccine, a sky piece, a water toy, a sauce and a fossil crystal

Each of these ran on the machine that touched it, or rolled on every copy. Now:

- **An obelisk** (`prop_obelisk_C`): a client refuses its walk box's touch and its `hookTension`. Its own player's step
  into the box is told to the host, whose copy wakes as that player's body; a hook's pull past 350 asks the host to free
  it. Its hum (`obelisk_loop`) and its freeing are named on the prop verb lane, and every client hums, glows and lets
  it go with the host.
- **A vaccine** (`prop_vaccine_C`): the shot is its user's (its effect and its hurt run on the user's machine), but its
  `used` is told to the host and named to every client, so its copies are empty everywhere and cannot be shot again.
- **A sky piece** (`prop_skypiece_C`): a client's capture is an ask the host runs; the host counts its captures and
  every peer takes its picture again when the count moves.
- **A water toy** (`prop_watoy_C`): a client's start is an ask the host runs, so its zero-g flight is the host's and
  crosses as the prop's motion; its being in flight is named, and every client plays its whirr.
- **A sauce** (`prop_sauce_C`): a client refuses its tick, so only the host's copy pours (and lights what is under
  it); its `drops` are named as they go, and a client plays the pour's sound for each (not its pour effect). A count
  above a copy's own is an older word and is dropped.
- **A fossil crystal** (`prop_fossCrys_C`): a client refuses its `timerJump`, so its hop and its burial are the host's
  rolls; the hop crosses as the prop's motion, the buried item on the build lane and its going as a prop destroy.

`[V]` (`coop/dev/entity_probe`, `batch4`, three peers): slot 1's vaccine shot left the syringe used on all three, its
sky piece's capture was the host's and both clients captured, its toy flew on the host with its whirr on both clients,
and its step into the obelisk's box woke the host's, which hummed on all three until slot 1's hook freed it. The host's
upside-down sauce poured 64 drops, which both clients counted down without pouring, and both clients refused the
crystal's timer. Not seen: the crystal's burial (its roll did not come up).

## A duck, a llama, a dream plush and a motion light

- **A duck** (`prop_duc_C`): its begin play loops a 60-300 s delay that hops it, unseen, to a random point and quacks,
  and its tick does the same when it falls out of the world. A client refuses the loop's comebacks (its graph run with
  no Blueprint frame calling: the latent resume) and its tick, so only the host's copy hops, and the hop crosses as the
  prop's motion. A client's use is an ask the host quacks; the host counts each quack its copy plays and every client
  quacks as the count moves (a joiner's catch-up takes the count without a quack).
- **A llama** (`prop_llama_C`): a client refuses its scare timer (`checkJump`); the host's scare launches it (the
  prop's motion) and its `h` is named, every client playing its cry and showing its light while it is set.
- **A dream plush** (`prop_dreamplush_C`): its sphere sets the dream odds of the machine it runs on for any main
  player entering; every peer now runs it for its own player alone. Its `isevil` (fire, water) is the host's and is
  named, every client running `upd`.
- **A motion light** (`prop_motionLight_C`): a client refuses its sensor (`Overlap`); the host's sensor sees every
  player's body and its light is named, every client showing it (its own timer clicks as it turns).

`[V]` (`coop/dev/entity_probe`, `batch5`, three peers): slot 1's use of the duck was quacked by the host and counted
on both clients; the host's duck, dropped below its fall line, hopped some 600 m and both clients had it within a few
units of the host's place, its quack counted. The host's llama scare showed its light on both clients for its 3 s;
the host's fire made the plush evil on both, and slot 1's plush touched by the host's body left slot 1's dream odds
alone. Slot 1 sent beside the motion light lit it on the host and both clients, and it went out on all three when slot
1 left. Not seen: the duck's 60-300 s hidden hop (its delay is longer than the run).

## An argm, a radiant argem, an unwise arir and a fillable pot

- **An argm** (`prop_argm_C`): a client's use is an ask; the host sets its saved `taken`, which is named.
- **A radiant argem** (`prop_radArgem_C`): a client refuses its hit; only the host's copy eats a shrimp (the shrimp's
  going crosses as a prop destroy), and its `i` is named, every client pulsing its light and playing its eat once.
- **An unwise arir** (`prop_unwiseArir_C`): a client refuses its hit; the host counts each shrimp it eats and each slap
  (its `i` back to none) and names them with its `i`, every client playing its eat, and on a slap its sound and a
  punch of its own player when within 2 m, as the host's copy punches the host's. A varg's hit still ends the host's
  game, and with it the session.
- **A fillable pot** (`prop_emptyFillablePot_C` and its two smaller kinds): a client refuses its dirt touch and its
  breaks; the host's `dirtlevel` is named, every client running `updateDirt`, and its turn into a full pot crosses on the
  prop lanes.

A state the host names to a joiner as it comes ready carries `catchUp`, so a count kind (a sky piece, a duck, the
arir) takes its count without playing it.

`[V]` (`coop/dev/entity_probe`, `batch6`, three peers): slot 1's use of the argm was the host's, on all three; the
host's argem's shrimp and the arir's five showed on both clients (its `i` 5 on all three); the host's first dirt clump
filled the pot to 3 on all three and its second turned it on all three, a late joiner included. Not seen: a slap (its
odds did not come up in five shrimps).

## A ritual knife, a rune altar and a furfur altar

- **A ritual knife** (`prop_ritualKnife_C`): its stab out bloodies it (`bloody`, its material in `upd`); a client's is
  told to the host, which bloodies its copy, and `bloody` is named, every client's copy bloodied too. Its gib crosses on
  the prop lanes and its hurt is its user's.
- **A rune altar** (`altar_C`, the level's): its `check` (a knife's stab in beside it) mints a lambert when its four
  runes are of their kinds. A client's check is refused and asked of the host, which runs the check of its own altar
  nearest that player (within 30 m), so only the host's runes count and its lambert crosses on the prop lanes.
- **A furfur altar** (`prop_furfurPAltar_C`): a client refuses its slots' touches and its tick. The host's `has_1`,
  `has_2` and `activated` are named, every client shutting each slot to its piece (the pieces' places cross as props)
  and, as it wakes, flashing its light and playing its sound; its furfur plush crosses on the prop lanes.

A blood pipe's spray (`prop_bloodPipe_C`) falls through the blood master, whose marks the spill lane already carries
(coop/world/spill_sync): a client's drops go to the host. Its spray was run on the rig, but among the other blood falling
there it was not told apart.

`[V]` (`coop/dev/entity_probe`, `ritual`, three peers): the host's two pieces filled the furfur altar's slots on all
three, and a burning gib in its sphere woke it, whose plush and `activated` reached both clients, a late joiner
included. Slot 1's knife stab was the host's and bloodied the knife on all three; slot 1's check of the rune altar was
run by the host.

## A dropped item

A bucket, bag or trowel a client drops reaches the host in the drop's save record. A class gate refuses a record the sender's own
drop does not await, and one with a number past its class's range (the water above `maxHeight`, soap above 10000, concrete
above 20 units or above the units the bucket had when its sender took it, a bag above its cap, a trowel above 5). A refusal
is final for the record: the element's rows are not held back, and the host's row of the element goes to the sender, when the
host's copy has an element id `[?]`.

## Open

- The pour props a dip or a tip births (`prop_sponge_bucketpour_C`) come from every peer's own tick, the client's matched to
  the host's births `[?]`.
- A soap's and a sponge's own amounts are not in their drop records: the host's copies read the class defaults `[?]`.
- A watered plant from a held bucket and a trowel's wall repair belong to other lanes.
- Every behaviour above is `[?]` until the lane's drill has run on the rig.

## Flour and a scuba tank, used on a prop

Two held items act as the tray's family does on what the player looks at. Flour's left click on a water bucket of 30 or more lowers the
water to 5 and makes a dough ball above it; a client's made the dough ball on that client alone while the host put the
bucket's water back. A scuba tank's left click on a scuba mask with no tank puts the tank's fuel in the mask; a client's
filled its own copy alone. Both now go through the same family: the host checks the bucket's water or that the mask has no
tank, writes the bucket (`bucket_sync` tells every player) and spawns the dough ball, or writes the mask's fuel, which
`prop_verb_sync`'s sweep names to every player with the mask's own `init`.

`[V]` (`coop/dev/entity_probe`, three peers): slot 1's flour on the host's bucket of 40 left 5 and a dough ball on
the host and slot 1, slot 2 sent the dough ball; slot 1's tank on the mask the host had emptied gave the mask its fuel on
the host, slot 1 and slot 2.

## A torch holder and a tripod

A torch used on a torch holder, and a camcorder on its tripod, are mounted the same way: the holder's `putTorch` and the
tripod's `putCamOn` copy the held item's record onto a new one attached to them. A client's stood on that client alone, so
for everyone else the torch or the camcorder was gone. Now the host runs them on its mirror of the asker's hand, which
carries the item's record (a new item of the class when the mirror is already gone), and the mounted item reaches every
player. A tripod's turns (its `ActionName` rotations and its wheel while used) step its angles and run `setAngle`; a client's
are told to the host (`PropVerbAsk` op 21, the three angles packed in its spare bytes), which turns its own, and its sweep
names the angles to every player, the camcorder on it turning with the host's.

`[V]` (`coop/dev/entity_probe`, three peers): slot 1's torch in the host's holder and camcorder on its tripod stood
mounted on all three, and its turn of the tripod to 20, 0, 30 reached the host and slot 2.

## A prop's own action 4, run by the host

A bandage bag's action 4 opens it (its opened bag in its place, a bandage beside it), a scuba mask's takes its tank off (the
tank beside it with its fuel, the mask empty), a toilet roll's tears a sheet off (at none, its empty roll in its place) and a
brick stack's takes a brick into the player's hands (the stack ends at none). On a client each made its props there alone
and moved its own copy's count, so a stack or a mask could give the same brick or tank twice. Now a client's action 4 on a
shared one is cancelled and asked of the host (`HostAction`, `coop/props/prop_act_hostact`, applied at the grant): the host
runs the prop's own action 4 with the asker's body as its player, or counts a brick off the stack and spawns it at the
stack's socket (the host cannot put an item in a client's hands, so the asker picks the brick up). The mask's fuel, the
roll's sheets and the stack's bricks go out on `prop_verb_sync`'s sweep. A poo striking a toilet roll is the host's strike
alone: a client's copy is refused it, and the host's explosion and both ends reach every player.

`[V]` (`coop/dev/entity_probe`, `hostact`, three peers): slot 1's action 4 opened the host's bandage bag, took the tank of 50
off the mask, tore two sheets off the roll (24 to 22) and took two bricks off the stack (48 to 46), the same on the host and
slot 1; slot 2 had the host's tank and counts.

## A leftover after eating

An eaten banana leaves its husk (a slip hazard) and an eaten food box its empty box, from the food's own `eaten`, which runs
on the eater's machine: a client's stood on that client alone. A client's `eaten` of either is now refused there and asked
of the host (`PropVerbAsk` op 22), which spawns the leftover where the world food stands, ahead of the eat's commit on the
one lane, or at the eater for a food eaten from the hand; the host's own eats leave theirs as before. `[V]`
(`coop/dev/entity_probe`, `leftover`, three peers): slot 1's world banana and food box and a banana from its hand left two
husks and an empty box on the host and slot 1.

## A compost bucket

A compost bucket (an open container) eats the foods put in it on each tick of its own (`freezed`, by their volume) and
builds a level from 0 to 5, and scrap paper used on it at 5 empties it and gives fertilizer. Each copy ate its own foods and
built its own level, and a client's harvest emptied its copy alone, so the host's stayed full and the fertilizer could be
taken again. Now its `freezed` runs on the host alone (the eaten foods' ends cross), `prop_verb_sync`'s sweep names its level
to every player (each copy's own `upd` shows it), and a client's harvest joins the used-on family: the host empties its
bucket and spawns the fertilizer at the asker. `[V]` (`coop/dev/entity_probe`, `compost`, three peers): the host's bucket at
level 5 showed 5 on slot 1; slot 1's scrap paper took it to 0 on both, and the fertilizer stood by slot 1 on all three.

## A varg plush and a Tio

A varg plush, lit, plays its song and at the song's end names itself coal (its look follows its name); water names it a
varg again. Each copy changed its own, and the host's change was never shown. Now a client refuses both, and
`prop_verb_sync`'s sweep names coal or not to every player, whose copy takes the name and its look. A Tio (`prop_shitlog_C`)
counts its hits and past 50 gives a gift, six a day. A client's own hit counted on its copy and gave its gift there alone;
now the client plays its knock and asks the host, whose copy counts the hit and gives the gift, which crosses as a host
birth. `[V]` (`coop/dev/entity_probe`, `groupc`, three peers): the host's varg turned coal and back on slot 1, and the
second client, joining after, took its last state; slot 1's 51 hits counted on the host alone, whose gift reached slot 1.

## A copper wire and a cig pack

A copper wire's uses (`uses`, which the host's crafts spend) were the host's alone, so a client looking at it read its old
count; the sweep now names them. A cig pack's last cig leaves its empty pack (the `cigop` row) where the pack was, which a
client's pack left on that client alone; it now goes to the host as a torn sheet does. `[V]` (`groupe`, three peers): the
host's wire at 2 uses read 2 on slot 1; slot 1's last cig left one empty pack, made by the host and seen by the second
client.

## A baguette's plush and a tied balloon

A baguette (`prop_cookingFood_french_C`) eaten while seated with a cigarette lit turns the nearest other baguette into a
Monique plush (`prop_moniquePlush_C`): its `eaten` spawns the plush where that baguette stood and destroys it. On a client
the destroy crossed and the plush stood on that client alone; the plush now goes to the host as a torn sheet does. A
balloon pack's left use on a nail (`prop_balloonPack_C`) spawns a balloon tied to it (`setNail`, which writes `nailKey`):
a client's tied balloon goes to the host the same way, its record carrying the key, and on every peer a balloon with a key
and no nail is tied to the nail of that key by its own `setNail` (`coop/props/prop_verb_sync`; a client's copy of the
host's nail is not in its gamemode's key map, where the game's own `processKeys` looks). `[V]` (`groupg`, three peers): the
host's and slot 1's balloons stood tied to the host's nail on all three peers; slot 1's eaten baguette left one plush, made
by the host and seen by the second client, and the other baguette gone.
