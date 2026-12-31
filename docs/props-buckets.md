# Buckets and cement bags

A world bucket's water, a concrete bucket's concrete and a cement bag's units are the host's on every peer, and a client's verbs
on them are asked of the host. The identity, birth and drop of the props themselves are on [props.md](props.md).

## What the game does

A water bucket (`prop_bucket_C`, and the base's mop bucket `prop_bucket_mop_C`, a bucket with nothing of its own) holds
`height` of water up to `maxHeight`, with `soap` and a brewing `alcoholP` that turns `alcohol` on at 1. Its tick eases
`height_interp` toward `height` and redraws the water; tipped, it pours; upright and in the water float list (`waterFloatMaster`'s `actorsInWater`, which a `waterVolume_C` overlap fills), it rises to the water's surface (`depth_w`) less its bottom point (`calcPoints`), inside `maxHeight`. A held soap adds its amount
to `soap`, a sponge or mop dipped takes 2 cm of water or one soap (a mop's dip names no tool), a clean jar takes a part of a brewed bucket's water. A cement bag
on a bucket with water makes it (`lib.replaceProp`) a concrete bucket (`prop_concreteBucket_C`) of
round(`height` / `maxHeight` * 20) `units`; a trowel takes one unit, the last turns the bucket back into a water bucket, and 600 s
dry it. A bag gives or takes one unit of another bag. Before the lane, each peer ran all of it on its own copies.

## Who owns what

- The host owns a world water bucket's `height`, `soap`, `alcohol`, `alcoholP` and `alcReady`, a concrete bucket's `units`,
  `dry` and `dryTimer`, and a world bag's `units`. A held item is its holder's own and reaches the host in its drop's record.
- A client's water bucket copy runs its own tick, for the water's look. At the tick's entry the host's last row is written
  into it (`coop/props/bucket_pin`), so what the copy's own code changed since lasts at most one tick and the water drawn is
  the host's, but for water the copy took or lost where the client carries it, which is asked of the host (below). A client's
  concrete bucket copy never runs its tick, and no peer's copy runs `deleteAlc`, which destroys the bread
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
| 8 | a held sponge or mop dipped | water above 10 cm, the branch (soap or water) equals the host's | one soap, or 2 cm of water |
| 9 | a held cement bag on a bucket | `canConcrete`, the units the water makes equal the client's | a concrete bucket of that many units replaces the bucket |
| 10 | a held trowel in a concrete bucket | the concrete is not dry | `takeConcrete` on the host's copy |
| 11 | a unit between the held bag and a world bag | the world bag can give or take | the world bag's units, one more or less |

A client's watch lets the game refuse where the Blueprint would refuse or do nothing; otherwise it announces the hold, asks and
cancels. A grant reserves the target for the sender until its commit; the client replays its half (the game's own verb, or for
9, 10 and 11 a spend of the held item) and commits 0 or 1. A dip's replay is the item's own click, which traces from the player's view at that moment: a player who looked
away from the bucket in the round trip misses it, so the replay then runs the granted bucket's `dipped` itself (a mop's
names no tool) and, when it dips, the item's own tail: wet, and the wade sound, without the click's arm swing. A replayed dip's own drop is put back
to the host's row at once, so the copy falls once, with the dip's row. At 1 the host reads the judge's condition again and writes the
recorded value; when its own player or tick changed the target in the round trip the apply is counted, not written, and the
asker's copy gets the host's row, sent to the asker alone. At 0 the asker's copy gets the host's row. A verb the client cannot
form from what it reads (the copy, the hold, the amount) is cancelled and said once, never run unasked on the shared copy. The
host counts the held cement bag's units itself, by the bag's key (`coop/items/item_contents`; [fuel-machines.md](fuel-machines.md), What an
item holds): from the take of the world copy it was taken from, else from the holder's profile bounded to the bag's 50, and its
class default of 50, said once, when a hold has no entry yet but the host observed its key. The mix and transfer judges refuse what
the count cannot pay, spend it whole or not at all, and the count ends with the item's drop, not with a hold or the peer leaving. A
trowel's take is the game's own rule. A mix or a transfer asked before the host has observed the held bag's key waits at its queue
head, in the same five-second window as a held pour, and is refused at its bound; that head blocks the sender's later requests for
the while. The host's own player's verb on a target a client has reserved is
cancelled for that round trip.

## The metal detector

`comp_metalDetector_C::checkRadius` runs every 0.25 s while the detector is
on. It traces 5 m along the detector's own forward vector, finds the closest buried item within 25 m of the hit that
lies ahead of the hit along that vector, and sets the strength (`powr`, 0 to 1) and the beep interval (`maxt`, 1 s down
to 0.05 s as `powr` to the fourth rises, 2 s with nothing found). Only with an item found does it show a pulse at the
hit (`eff_metalDetectorPulse`) and beep at the pitch 1 to 1.5 (`powr` squared); with none the beep stays at 0.8. After
each of its own checks, the holder sends what the game wrote (`DetectorPulse`, `coop/props/detector_sync`, read by
`ue_wrap/devices/metal_detector`): with an item found, the hit, its normal and the strength; with none, an empty check.
The host judges a client's check by its budget (a detector checks four times a second; a burst of six, refilled five a
second) and, for a found one, its hit within 10 m of the client's body; it plays what passes and passes it on, with
the slot of the sender it saw whatever the message says. The other players show the pulse and beep at the holder's
body, on the game's own interval and pitch, while the holder's checks keep coming, silent past 20 m: the beep has no
falloff of its own, since the game plays it for the holder alone `[?]`. A check is a transient act, so a
joiner is replayed nothing: the checks of a detector already on reach it once it is world ready. Each found check
restarts that holder's one beep on the others' machines, as the game's does on the holder's, besides the tick's. The drill
is `detector_drill` (`pulse`, `forged`).

## A tipped bucket's pour

A water bucket tipped while it simulates, in a player's grab, pours from its tick: 0.1 s after the tick cuts `height` to what
the tipped rim holds, it spawns one `prop_sponge_bucketpour_C` per 2 of the eased drop at its `pour` point, with the bucket's
velocity and a scatter. The tipped pour reads neither `soap` nor the brew, so plain, soapy and brewing water pour alike. A
blob that lands cleans the grime whose box holds its hit point (`cleanSponge`), puts out fires near it and shorts a screen.
A client's pour was its own world's (Ghezra/Multivoid issue 44): its blobs never crossed, its cleaning was a fall the host's
judge refuses for want of a sponge (`coop/interactables/grime_judge`), and the host's copy, moved by the client's grab,
never poured. Now (`coop/props/bucket_pour`, `BucketPourAsk`) a blob born near a bucket the client moves, within half a
second of water its copy lost on its own, and not a host blob's copy (bound to an element by the next frame), is sent to the
host with its place and velocity and removed on the client; one born with no such fall is removed and not sent. The host
takes it when the bucket is in the sender's grab, the blob within 3 m of its copy, the sender within sixty blobs a second and
the sender's balance for that bucket allows it: it spawns the blob itself, so every peer sees it and its cleaning, fire and
short are the host's. Each fall the host grants adds its centimetres and four more to the balance, and what is left over
lapses 2 s after the last fall. A running pour's blobs come ahead of the fall that will tell of them, so a sender may take
them ahead, up to half the host's water in centimetres plus one: a debt the next falls pay, which ends with the bucket, the
sender's leaving or the session. The water is the level's to carry, below `[?]`. `[V]`
(`coop/dev/entity_probe`, `VOTVCOOP_ENTITY_PROBE=pour`, three peers on build 357, before the level lane): slot 1 grabbed a
full bucket (36.6) and held it turned over a blood stain; the host spawned its 8 blobs, and the stain fell from 100 to 56.8
on the host, on slot 1 and on a slot that joined after.

## A carried bucket's water

A bucket a client carries changes by the game's tick on the client's copy, up in standing water and down where the tipped rim
cuts it, and the host's row, written at that copy's next tick, took the change back. Now (`coop/props/bucket_own_water`,
`BucketLevelAsk`) the pin reads the copy: a rise past the host's last row, or a fall past it on a copy the player moves, is
asked of the host with the level reached, one ask open per bucket, and the copy keeps its water until the host's answer, its
row flagged `kBucketAnswer`; a level the copy has moved on to is asked next, 100 ms after the last at the soonest. A level
the host did not take is put back and no change asked for 1 s, and an ask with no answer in 3 s is given up `[?]`. The host
(`coop/props/bucket_level_judge`) reads twelve asks a second of a sender and judges each on its own copy. A rise is judged
by the game's own fill rule: the sender's body within 3 m, the copy upright, a water volume's box holding its bottom point,
and the level no higher than that water's surface less its bottom point, nor `maxHeight`; a water volume is `waterVolume_C`
or any loaded subclass of it, not frozen, its box and surface widened by 40 cm, as the host's copy of a carried bucket
stands where the puppet's hand is. A fall is granted to who moves the bucket, its grab or its syncer row, down to empty. A
level written is repainted (`upd`, which a copy in a client's hand does not tick) and sent as a row. A row that lowers a
copy's `height` lowers its drawn `height_interp` with it, so the copy pours nothing of the difference, and a fall the host
writes into its own copy lowers it the same way `[?]`. The drill is `bucket_fill_drill`: `on` (reds `bucket_red=pin` and
`level`) and `pour`, where the client pours its bucket out and holds each ask for a fall until six blobs have gone, so they
run ahead of the fall as on a slow link (red `bucket_red=debt`, the host takes none ahead; not yet seen to fail `[?]`).

## A soap bar's uses

A soap bar (`prop_food_soap_C`) used on a held dry sponge takes one of its `soapAmount`, which its record keeps, and soaps
the sponge; at none it goes. The count is the host's (`coop/props/prop_act_soap`, a family of the prop-verb lane): every use
of a shared bar with a dry sponge in a client's hand is cancelled and asked, not only the last. The host judges it (a sponge
in the sender's hand, the lane's usual reach, a burst of four asks and then two a second), the asker's copy replays the
game's own `playerUsedOn` on its sponge, and at its commit the host takes one from its own bar; at none the bar is
destroyed, which reaches every player as any destroy of the host's does. The count left is the family's state, sent to every
client and to a joiner; a refusal or an abort sends the asker the host's count, which puts its copy back. The host's own use
runs the game's body and the count is told after it. A sponge's own soap is not shared: the sponge's record keeps its
`power` and no soap `[RD]`, so the soap is that of the player who holds it. `[dev] soap_drill` drives the two uses, with
`soap_red=ask` as its red; it has not been run `[?]`.

## A workbench's craft

A workbench (`prop_workbench_C`) crafts through its own `craftItem`, which the crafting menu's pick runs on the picking
player's machine: the bench's `Update` reads the props in its box, and when the pick is one of the crafts they make, the
recipe (`list_craftrecipes`) joins the save's learned recipes, its ingredients in the box are destroyed, its results
spawned over the bench and a 2D sound played. A client's craft destroyed the ingredients for every player (a client's
destroy of a prop crosses) but spawned its results on that client alone (a client's spawn of a shared prop never reaches
the host), so the results were lost to the world `[V]` (before: slot 1's coalToSmall left its own copy four coal pieces
and the host none, and the host's coal gone). Now (`coop/props/craft_sync`) a client's `craftItem` is refused and asked of
the host (`CraftAsk`: the bench's element id and the pick). The host judges it (a workbench, the sender's body within 4 m
of it, two a second, a pick of letters, digits and underscores) and runs the bench's own `craftItem` on its copy, whose
destroys and spawns the prop lanes carry to every player. A refused craft, or one whose ingredients are not on the host's
bench, does nothing, without a word to the asker.

The learned recipes are the host's save's `crafts`, which `saveSlot_C::addRecipe` appends to (with its "New craft recipe
added" hint and the crafting book's refresh); the workbench's craft is its only caller. Each recipe the host's save
learns goes to every client (`CraftRecipe`), whose own save slot's `addRecipe` takes it, so every player's crafting book
shows it; a joiner gets the host's whole list at its world-ready, and `addRecipe` does nothing for a name already known.
The name is read from the list `addRecipe` appended to, as its parameter is a reference its frame does not hold.

The craft sound was the game's 2D `craftsound`, played on the machine that ran the craft. A pre-hook on
`GameplayStatics::PlaySound2D` refuses it on every peer when a workbench plays it; the host plays it at the bench instead,
with the game's default attenuation, and sends the bench's place (`EventCue` 142), where every client plays it too, so
every player near the bench hears every craft and no one far off does.

`[V]` (`coop/dev/entity_probe`, `craft`, three peers, build 373): before, slot 1's coalToSmall left its own copy four coal
pieces and the host none, and the host's coal gone. After, slot 1's craft ran on the host, which lost its coal and gained
four pieces, as slot 1 did; the host's save learned coalToSmall and slot 1's took it; the host's own coalToBig then made
one coal of the four on every peer and every save learned it; slot 2, joining between the two crafts, got the host's
learned list at its world-ready and coalToBig live, and found the same two coals. Each craft played its sound once at the
bench on all three peers, the host's 2D play refused each time.

## Buried loot, digging and the metal detector

The underground spawner (`undergroundGarbageSpawner_C::Timer`) buries a random item (a `dirthole_item_C`, ten minutes'
life) near the gamemode's `mainPlayer`, so each machine buried its own loot around its own player. A shovel's dig
(`mainPlayer_C`'s `dig` notify) spawns a `dirthole_C`. Its begin play is the reveal: the buried item within 40 cm gives
up its item, and the buried item goes. A hole has no save. Before, the host's buried coal never reached slot 1, and slot
1's dig revealed its own copy of an item on slot 1 alone `[V]`. Now:

- **Spawner** (`coop/world/dig_sync`). A client's timer is refused. After its own run, the host runs it once for each
  client's body, so loot still turns up around every player. Buried items cross on the build lane (`Kind::Buried`).
  Their copies don't tick (so they never run out their own life), and get their key from the record, because the
  item's own `loadData` doesn't set it.
- **Dig**. A hole's reveal is refused on a client. A hole the client's own player dug goes to the host (`DigAsk`: place,
  rotation, ground) and is taken away. The host checks it (the sender within 5 m, three a second) and digs the same
  hole, whose reveal runs there and whose item crosses on the prop lanes.
- **Holes**. The host names each of its holes to every client (`DigHole`, and to a joiner when its world is ready), and
  names its going. A client shows a copy. A dirt ball touching a copy is refused, since the host's ball fills the
  host's hole. A client's use of a copy with a held dirt ball is refused too and asks the host nothing `[?]`.
- **Detector** (`coop/props/detector_sync`). `comp_metalDetector_C::checkRadius` runs every 0.25 s while the detector is
  on. It traces 5 m along the detector's own forward vector, finds the closest buried item within 25 m of the hit that
  lies ahead of the hit along that vector, and sets the strength (`powr`) and the beep interval (`maxt`). It then shows
  a pulse at the hit and beeps (`detectbeep`). After each of its own checks, the holder sends the hit, normal, strength
  and found flag (`DetectorPulse`). The host plays a client's pulse, if its hit is within 10 m of the client's body, and
  passes it on. The other players show the pulse and beep at the holder's body, with the game's own interval and pitch.

On the rig (`VOTVCOOP_ENTITY_PROBE=dig`, three players) `[V]`:
- The host's buried coal reached both clients.
- Slot 1's dig reached the host: the host dug, revealed the coal, and its hole and coal showed on all three.
- Slot 1's detector found the coal (strength 210), and the host and slot 2 showed its pulses and played the faster beep.

Not checked on the rig: the real shovel montage (the drill's `useShovel` plays no notify there), a fill, or a bury.

## A vending machine

A vending machine (`prop_vending_C`, and the soda machine below it) keeps its balance and each item's stock in its own fields.
A coin (`pmoney_`) used on it adds to the balance, action 4 buys the item the player looks at, and action 7 drops the balance
back as coins. Each ran on the machine that did it, so every player had a different balance and stock, and a client's coins and
purchases were its own. Now the machine is one family of prop_act's registry (`coop/props/prop_act_vending`, family 17):

- **Client:** its coin, buy and change are cancelled where they enter and asked of the host (`PropActRequest`, the op in the first
  byte of the verb, a buy's item name after it). A coin stays in the asker's hand until the host answers: a grant destroys the
  asked coin wherever it is now, in hand or dropped, and a refusal leaves it, an answer that comes late included (the ask carries a
  number of its own, which the answer brings back). The same coin asked twice while its first ask is open is one ask. A buy or
  change shows the game's own hint, which the host's copy raises inside the asker's requester-feedback scope. Its restock
  timer is refused.
- **Host:** judges each ask (the prop's class, the sender's reach, a coin by the hand lane's own record of the sender's hand, a buy's
  item in the machine's list) and runs the machine's own verb on its copy. The coins and items that verb drops sync through the prop
  lanes. The balance and the stock are one state kind (`PropActState`, kind 6: the balance as an int32 and the stock of each item as
  an int16), told to every client where the game changes them (the machine's ubergraph, except its tick entry, and `loadData`) and
  to a joiner in the state snapshot; a client writes them and redraws the item boxes, and holds a state for a copy whose stock list
  is not the host's size until it is bound or its own `loadData` has run.
- **The record:** the prop record lane (`prop_save_data`) covers a vending machine, which no other lane claims. The balance
  (`ints[2][0]`) and the stock (`ints[4]`, as many items as the class's default object holds, read at the install: seven for both machines) are declared the state kind's alone, so a record
  never writes them on any peer. The prices and items stay the record's, and a client's own record of a machine is refused whole by
  a record gate (`vending_record_gate`) and answered with the host's row and the host's state, so a client cannot set a machine's
  balance, stock or prices, nor the restock fields the record also carries.

The coin is judged at the level of a prop in a player's hand (its holder's own, `mirror_gate.h`): a coin is a plain `prop_C` with
no hand record, so the host cannot know which coin a client holds, and a client that states a false hand can have a coin counted.
This family is not money-safe; exact coin authority is the money-authority work's. `[?]` until the vending drill has run on the rig.

## A dropped item

A bucket, bag or trowel a client drops reaches the host in the drop's save record. A class gate refuses a record the sender's own
drop does not await, and one with a number past its class's range (the water above `maxHeight`, soap above 10000, concrete
above 20 units, a bag above its cap, a trowel above 5). The item-contents gate holds a concrete bucket's and a bag's units to
the host's count of the dropped item (`coop/items/item_contents`). A refusal
is final for the record: the element's rows are not held back, and the host's row of the element goes to the sender, when the
host's copy has an element id `[?]`.

## A wire

A wire (`wire_C`) ties two props, a building piece or another wire's end, and carries a battery's power to a bulb, a button or a
switch. It is an `actor_save_C` with a save key and no prop, so no prop lane carried it: the wire tool (`prop_wire_C`) spawned
one on the drawer's machine alone, and a cut ended one there alone. Now (`coop/props/wire_sync`) a wire is the host's:

- **Drawn.** The tool runs `attach_a` on the first aim and `attach_b` on the second. The host's own is sent as `WireBorn` (571):
  its save key and its two ends, each the actor's element id (or another wire's key and which of its ends) and the place in that
  actor's own frame. A client's wire is taken down where `attach_b` would run and its ends are asked (`WireAsk`, 570); the host
  makes the wire by the same two calls and every peer gets the birth. A birth whose end has no actor yet waits for it: a prop's or
  a piece's bind (`bind_wait`), or the birth of the wire it is on, and by that wire's own ends.
- **Cut.** Every action of a wire's menu destroys it. A client's is refused on its copy and asked (`WireCut`, 572); the host's
  cut goes to all. A wire whose end is destroyed ends itself on every machine, so nothing is sent. A wire drawn from a cut
  wire's end is told anew on the prop that end stood on.
- **Judged.** Per sender: alive, both ends or the wire here, each end's place within its actor's bounds (50 cm over), and the
  second end's place or the wire within the use trace's reach (200 cm, the authority's allowances on top). A draw also asks the wire tool in the sender's hand, or put away in the last 10 s; a cut
  is anyone's. The first end keeps no distance bound: the game has none, and the player walks between the ends.
- **A joiner.** A save keeps a wire's class, place and key, and neither of its ends, so a joiner loads every wire loose. The host
  keys and keeps each wire as it is drawn, before anyone comes too. At its world-ready a joiner is told every key cut this session
  and every wire that stands: its loose copy is made again on the host's ends. A wire the host itself loaded from a save is loose
  on the host as in the game alone, and on the joiner alike.

A wire to the level's own geometry or to a creature has no name another peer knows: the host keeps its own alone, a client's is
taken down. What runs through a wire (a battery's pass, a button, a switch, a spark) is each machine's own still `[?]`.
Drill `wire_drill` (`play`, `join`), reds `wire_red`.

## A held tool

A tool in a player's hand ran its verbs on that player's machine alone: the others held a display copy that showed nothing.
Now (`coop/props/hand_tool_show`, kind `HandToolShow`, 646) its state or cue is shown on every peer's copy of that hand:

- **Flamethrower** (`prop_flamethrower_C`), a state: burning from the left press to its release or a change of the hand. A
  copy sets `eff_flamethrower` and `Audio` active and leaves its tick off, so it casts no `fireRay`; the holder's ignites are
  the fire lane's.
- **Crank flashlight** (`prop_equipment_flashlight_c_C`), a cue: each `crank` turns the copy's two lamps on and plays its
  crank fade from the start, whose end puts them out; `crank` itself would open a name tag on the viewer's screen.
- **Arir gun** (`prop_arirGun_C`), a state (open, set on a copy by the wheel's own action once its montage allows) and a
  cue (one shot). A shot's hits are the host's alone: every other machine cancels each beam's begin play and draws its
  line, light and flash, so the sounds of the hits are lost for a client and the gun's own shot sound stays. The host fires a
  client's shot from its copy of that hand, turned as the holder looks, at most 5 at once and 10 a second, when that slot's
  gun is open. A loose gun fired by a hard hit fires on the host, which names it by element id. A gun a
  client threw or syncs takes its hit on that client, whose fire is cancelled and asked of the host; the host fires its
  copy when the sender threw or syncs that gun, no hand holds it, and the shot budget has room. A struck player is hurt once,
  by the host's beam. A dead or fallen sender's hand fires nothing; a loose gun it threw or syncs still fires at its hard hit, as in the single game. A gun taken out of the pocket already open is said open after its hold. A gun fires from a hard hit
  once: the host sets its copy's `fired` when it fires on an ask and refuses a gun that has fired; a client's copy clears its
  own after a cancelled hit and the host's word sets it, so a hit that was not asked, or was refused, is taken again once
  the gun's `reload` runs out `[?]`.
- **Over the record.** A copy is also written its hand's saved record (`coop/player/hand_record_sync`), and an arir gun's
  says whether it was open when it was read. The write keeps the copy's own `opened`, so a copy is opened and closed by
  the holder's words alone, and a new copy takes them from the lit state `[?]`.
- **Judged.** A client's word goes to the host, which takes it when that slot's hand holds the tool's class, at most 8 a
  second for each sender; an off is always taken. A refusal is counted and said once per 10 s.
- **A joiner** is sent every lit state at its world-ready; a cue is not replayed.

Drill `hand_tool_drill` (`play`, `join`, `throw`), reds `hand_tool_show_off`, `hand_tool_beam_twice`,
`hand_tool_beam_delivery_off`, `hand_tool_keep_off`, `hand_tool_join_off` and `hand_tool_ask_off`; not run yet `[?]`. While the host's copy of a client's gun follows that client, its physics is off, so
only a simulating body striking it raises a hit of its own `[?]`.

## Open

- The pour props a sponge's dip births (`prop_sponge_bucketpour_C`, the bucket's `getFromWater`) come from its own peer `[?]`.
- A soap's and a sponge's own amounts are not in their drop records: the host's copies read the class defaults `[?]`.
- A watered plant from a held bucket and a trowel's wall repair belong to other lanes.
- Every behaviour above is `[?]` until the lane's drill has run on the rig.

## A workbench's craft

A workbench (`prop_workbench_C`) crafts through its own `craftItem`, which the crafting menu's pick runs on the picking
player's machine: the bench's `Update` reads the props in its box, and when the pick is one of the crafts they make, the
recipe (`list_craftrecipes`) joins the save's learned recipes, its ingredients in the box are destroyed, its results
spawned over the bench and a 2D sound played. A client's craft destroyed the ingredients for every player (a client's
destroy of a prop crosses) but spawned its results on that client alone (a client's spawn of a shared prop never reaches
the host), so the results were lost to the world `[V]` (before: slot 1's coalToSmall left its own copy four coal pieces
and the host none, and the host's coal gone). Now (`coop/props/craft_sync`) a client's `craftItem` is refused and asked of
the host (`CraftAsk`: the bench's element id and the pick). The host judges it (a workbench, the sender's body within 4 m
of it, two a second, a pick of letters, digits and underscores) and runs the bench's own `craftItem` on its copy, whose
destroys and spawns the prop lanes carry to every player. The host runs it inside the asker's requester-feedback scope
(`coop/requester_feedback`), so the game's own words for the craft are the asker's, never the host's: "Cannot craft" for a
pick the bench's box cannot make (`craftItem` reads the box itself, so the host needs no check of its own) and "New craft
recipe added". A craft the host refuses (out of reach, too fast, a malformed pick) plays the game's refusal sound for the
asker alone, and a craft that arrives while those seams are not up yet is refused, counted and said once. A client whose
link is down refuses its craft, which would run on its copy alone. A workbench is `prop_workbench_C` or one of its kinds,
the portable bench and the cutting board, which declare no `craftItem` of their own and craft through the workbench's;
the lane resolves the workbench's class once and compares pointers up the bench's class chain, so a kind is judged,
asked and heard as the workbench is. The craft drill's `kind` arm crafts at a portable bench (red: `craft_bench_kinds_off`).

The learned recipes are the host's save's `crafts`, which `saveSlot_C::addRecipe` appends to (with its "New craft recipe
added" hint and the crafting book's refresh); the workbench's craft is its only caller. Each recipe the host's save
learns goes to every client (`CraftRecipe`) at that moment, whose own save slot's `addRecipe` takes it, so every player's
crafting book shows it, and `addRecipe` does nothing for a name already known. A joiner's save carries what the host
knew at the join's capture (the host's live save slot, taken through the game's own save path, `crafts` included); the
session's pre-world gate drops a live `CraftRecipe` to a slot before its world-ready, so the host sends the whole list
again at the joiner's world-ready, which covers a recipe learned since the capture and costs nothing for one the save
already carried. The name is read from the list `addRecipe` appended to, as its parameter is a reference its frame does
not hold. A client learns each received recipe quietly: its `addRecipe` runs with `addHint` refused for the span of that call
(a script-gate watch that cancels only while the flag is set), so a joiner with N recipes gets no burst of N hints. One
rule: the "new recipe" hint belongs to the player who crafted, the host's own craft showing it on the host and a client's
reaching that client through the scope. Accepted: a host's cheat-menu write to `crafts` reaches clients at their next join
only, and a recipe that is new to the asker's book but already known to the host's gives the asker no hint. A recipe sent
to a peer whose save is not loaded yet is dropped there and covered by the send at its world-ready; the craft itself is
instantaneous, and its destroys and births reach a joiner through the prop lanes' snapshot.

The craft sound was the game's 2D `craftsound`, played on the machine that ran the craft. A pre-hook on
`GameplayStatics::PlaySound2D` tells the craft sound by its `Sound` parameter (a pointer compare against the held sound,
else a compare of its name index against the name interned once at install; the sound is held once seen) and its
source's class, and refuses it on every peer while a session runs; the host plays it at the bench instead, with
the game's default attenuation, and sends the bench's place (`EventCue` 142) at once, where every client plays it too, so
every player near the bench hears every craft and no one far off does. The hook is installed once the requester
feedback's seams stand, so it is the outer of the two PlaySound2D hooks (the last installed runs first): the craft sound
of a craft run for a client is refused here before the feedback's hook, which would send it to the asker alone, sees it.
The asker's scope, the quiet books and the hook's order are `[?]` until the craft drill (`craft_drill`) has run on the rig.

`[V]` (three peers, before the lane): slot 1's coalToSmall left its own copy four coal pieces and the host none, and the
host's coal gone. `[?]` after: slot 1's craft runs on the host, which loses its coal and gains four pieces, as slot 1
does; the host's save learns coalToSmall and slot 1's takes it; a joiner's save holds the host's book, a recipe learned
between the capture and its world-ready included, and finds the same coals; each craft plays its sound once at the bench on every peer, the host's 2D play refused. The craft drill's craft
and join arms prove the craft, the book and the joiner's save on the rig.

## Sinks, toilets and showers

Each keeps one saved value, `clean`, 0 dirty to 1 clean. A sponge's stroke or a pressure washer's drop raises it
(`cleanSponge`), and a use of a toilet lowers it by a roll of 0.1 to 0.15. The value is the host's
(`coop/interactables/surface_wash`). A client's body still runs at once on its own copy, and what it changed is asked of the
host (`SurfaceWash`), small changes summed to a hundredth: the host judges the sender's world, the tool in its hand and its
reach, changes its own copy and tells every client the value. The host's own washes and uses are told the same way. A refused
sender is told the value the host holds. A joiner loads the values in the host's save, and is told again those that changed
since the world began, for they may have moved while it loaded. The fixture is named by its save key. The drill is
`coop/dev/fixture_wash_drill`.
