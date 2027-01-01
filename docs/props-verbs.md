# Prop verbs

A verb a client does to a prop whose state lives in the prop itself (a flag, a count, a fill) is the host's, family by
family: the host judges the client's ask, runs the verb or has the asker's copy replay it, and tells every client the
prop's state. The first two families are the treasure chest and the bee box. They are two entries of prop_act's family
registry (`coop/props/prop_act_families`), the front end every client-asked verb on a prop shares. The identity, birth and
drop of the props themselves are on [props.md](props.md); the light, hot plate, beacon and smoke detector switches, a third
entry of the registry that runs on the host the same way the chest does, and the butter churn, whose crank, pour and take are two more entries, are
on [props-switches.md](props-switches.md). A vending machine's coin, buy and change are one more entry that runs on the host, with the machine's
balance and stock as its state ([props-buckets.md](props-buckets.md)).

## What the game does

The treasure chest (`prop_treasureChest_C`) takes its key when a `prop_treasureKey_C` touches its sphere (the key
destroyed, `hasKey` set), opens on action 4 when it has the key and is shut (`opened`, its sound and lid timeline; the
timeline's end sets `hasGold`), and on action 7 clears `hasGold` and adds 5000 points to the balance with a hint. The bee
box (`prop_beebox_C`) takes bees from a held `bhive` on `playerUsedOn` (`hasBees`); while it has bees its tick runs
`pollinate`, which half the time adds one to `honey` and past 100 sets `full`; with an empty jar (`cleanjar`) held and
`full` set, `playerUsedOn` destroys the jar, puts a jar of honey in the player's inventory, empties `full` and `honey` and
spawns a wasp swarm. Each ran on the machine that did it: every player's chest and hive stood apart, and a client's gold
added points to a balance the host overwrites.

## How it works

A client's verb is refused where it enters (the chest's `actionOptionIndex`, the hive's `playerUsedOn`) and asked of the
host as a prop_act request (`PropActRequest`, family 12 for the chest, 13 for the hive, the op in the first byte of the
verb word), so nothing of it runs on the copy until the host answers. The key's touch and the hive's rolls are refused on a
client outright. The host judges the request as every prop_act verb is judged: the sender's world, its life (a dead asker is
answered `Dead`), the prop by element id and its class, nobody else holding or reserving it, the sender's reach, and then the
family's own conditions on the prop's state and, for a verb that takes an item, the item in the sender's hand.

The chest's open and gold are run by the host (`Apply::HostRun`): the open with the sender's puppet as the player, the
gold by clearing it and adding the points to the shared balance, the hint raised inside the asker's requester-feedback
scope so it shows for the asker alone. The verb waits at the head of the sender's queue until that feedback is ready (up
to five seconds), and the reservation ends with the run. The hive's bees and honey read and fill the asker's own hand, which
on the host is a puppet's, so the host cannot run them: they are `Apply::AtCommit`. The host judges, reserves the hive for
the asker and grants; the asker's copy replays its own `playerUsedOn`, the bees or the jar leaving its hand (the jar of honey
into its own inventory), and commits whether the item went; the host then re-reads the hive, spends the item through the hand
lane's record (`coop/player/hand_spend`), changes its hive and tells every client. A second ask on a reserved hive and the
host player's own use of a reserved hive are refused; a peer that leaves holding a grant spends nothing.

Both props carry a state kind (`coop/props/prop_act_state`): the chest's key, open and gold bits, the hive's bees and full
bits and its honey. Every change of such a prop (a verb, the key's touch, the host's own play, a roll that moves the honey by
ten) is sent to every client when it differs from what they were last told (`PropActState`, the family's own bytes), and a client writes
it through the family's own `write`: a live open runs the chest's own `open()`, a joiner's open chest is written open. The
fields the state owns of each class's save record are declared owned on every peer (`coop/props/prop_record_claims`), so no
record writes them. A refusal the host decides reaches the asker as a hint with the line and the game's refusal cue, sent ahead of the reply; the asker's own chat line shows only when that hint did not come.

An ask still at the head of its queue two seconds after it arrived is named in the host's log with what it waits for, once per
cause for each player (not ready, another ask's reservation, no body, contents owed, a held key, the feedback seams, or not
judged at all). A client whose ask got no answer in ten seconds logs how many messages the host has sent since: on the ordered
lane, how many of those were the join's own snapshot, and on the fast lane `[?]`.

The host queues two asks per player (a family may name more) and refuses the next. An ask a client gives up (ten seconds
without an answer, or a newer wish for the same target) is withdrawn at once, by a `PropActCommit` of 0: the host takes it out
of the queue, or ends the reservation of a grant that was on its way, so it stops counting against the player `[?]`.

## Ghezra/Multivoid's families

Ghezra/Multivoid carried about forty more props on a lane of its own (#312-#349), with its own judge and a 250 ms host sweep
of every swept prop. They come over as prop_act families, each a file of `coop/props/` with an entry in the registry, a byte
from the registry's next free numbers (23 on) and, where the prop keeps state, a state kind of the next free number (12 on) whose six bytes
(`coop/props/prop_act_kit`) are the prop's class in its family's list, a flags byte and an int32. No sweep reads them: the
host's bodies that move a state are watched and tell it, and a joiner takes it in the snapshot. `prop_act_kit` holds what the
families share: a field or component by name, a family's ask (its op in the first byte of the verb word, its argument after
it), the reply's count for the drill, and the six-byte state.

- **Stock** (`prop_act_stock`, family 23, state kind 12, HostRun): a scuba mask's tank, a brick stack's bricks, a toilet roll's sheets, a compost
  bucket's level (eaten on the host alone), a copper wire's uses, a Firetank gas tank's fuel, a disc box's list, a pumpkin
  pie's and a shrimp bowl's counts, a gamer yogurt, a librarian candle's light, a pizza's lid and slices and a vaccine's `used`.
- **Kitchen** (`prop_act_kitchen`, family 24, state kind 13, HostRun, a wanted state): a microwave's timer and start, a mini oven's dial and
  switch, a grill's fire put out and lit; the grill's lid and coals are the Consume family's. Its state is the six bytes and
  the seconds a running microwave has left (ten bytes), which a joiner takes as they stand and the change test leaves out.
- **Consume** (`prop_act_consume`, family 25, AtCommit): a client's own use that feeds or hands it something and spends a count:
  a vaccine's shot, a pizza's bite, a pie's slice, a shrimp, a gamer yogurt, a disc box's take and put, a gas can's fill
  from a Firetank tank, a grill's lid and coals. The asker's copy replays the use and commits whether the count moved;
  the host spends it (a can's amount is read off the host's copy of the asker's hand). A commit the host refuses, or an abort,
  sends the asker's copy the host's state.
- **UsedOn** (`prop_act_usedon`, family 26, AtCommit): a held item used on a prop that turns it into another. Cookie dough on a
  baking tray, a dough ball on a bread mold, fries on a meatball, scrap paper on a full compost bucket (its fertilizer at the
  asker), flour on a water bucket of 30 or more (a dough ball), a scuba tank on a mask with none, a torch in a holder and a
  camcorder on its tripod. The asker's replay ends its own held item; at the commit the host spends the hold and makes the
  result, so the result and the old prop's end reach every player. Its op is the kind (1..8); a tank's fuel is the host's read of
  its copy of the asker's tank.
- **TorchTake** (`prop_act_torch`, family 28, AtCommit): a client's take of the torch a holder holds, asked naming the mounted
  torch. A client's copy of a holder never learns the host's torch, so it is found standing at the copy's `hold`; the replay
  re-keys that copy first, since the game's take spawns the hand's torch from its save data, key and all, and that torch's end
  in the hand would otherwise end the host's mounted torch by key ahead of the commit. A holder's own begin play mounts a torch;
  a client's copy is refused its own. A holder spawned in play shows the host's begin-play torch on no client (it is not
  sent), so only a torch a player put in is taken by a client `[?]`.
- **HostAction** (`prop_act_hostact`, family 27, HostRun): a client's action 4 on a bandage bag (opened, a bandage made), a scuba
  mask with a tank (the tank taken off), a toilet roll (a sheet torn off) or a brick stack (a brick taken). The host runs the
  prop's own action 4 with the asker's body, so what it makes is the host's and reaches every player, and the count moves on
  the host alone (the stock carries it). A brick stack's brick is spawned at its socket and given to the asker's hand
  (`coop/props/hand_give`) `[?]`. Its op is the kind (1..4).
- **TrashPile** (`prop_act_trash`, family 39, state kind 21, HostRun): a take from a dispenser pile by hand or by the
  vacuum; the pile's two counts are its state. See [piles.md](piles.md) `[?]`.
- **Gadget** (`prop_act_gadget`, family 29, state kind 14, HostRun, a wanted state): a camcorder tripod's angles (each turn asked as the angles
  it leaves) and a table clock's alarm (its menu's setting and its switch; a want may stop a ringing, never start one); and a
  Lambert's heal, kept to each machine's own player while that player's (scaled) capsule is in the Lambert's 250 cm sphere, its beam hidden otherwise as the game's own body hides
  it. A copy runs the host's told angles or alarm whatever its own fields hold.
- **Touch** (`prop_act_touch`, family 30, HostRun): a spatula's flip (the asker holds a spatula), a spooky pumpkin's take, a food's slice, a
  safe's opening (the safe is locked on the host's copy and the ask carries the typed code, which the host compares with the safe's
  own, or none with a hacksaw in the asker's hand: what the game's entry and its hack require); and the host's bodies a client's
  copy of a shared prop never runs (a dirty jar's wash by either water entry, a soft physgun's tick and charge, an IGP's and a gravity gun's microwave,
  a gray boar's drive and punch, a popcorn bag's pops; a copy of the client's own keeps its body). A client's swing at a Tio is
  the hit lane's (`coop/player/hit_intent`).
- **SafeLock** (`prop_act_touch`, family 32, state kind 15, state only): a safe's `locked` and `password`, which the host holds
  and every copy takes (a copy's own door otherwise unlocks it on a code typed there, and each copy rolls its own password). The
  flags are `locked` and the password's digit count, the int32 its digits. Any refused ask of a prop sends the asker the
  state the host holds of that prop, whichever family was asked and wherever the refusal came from (the host's own checks, the
  family's judge, a run that did not land), so a safe's copy relocks.
- **Self** (`prop_act_self`, family 31, HostRun): a verb whose target is the asker's own player (the judge reads a Player target
  as its puppet's body and refuses one naming another): a bunny egg's last bite, an eaten banana's, food box's or coffee's leftover,
  the car keys' alarm (every other peer's car sounds by event cue 144), a rune altar's check (the knife's own 20 cm test around
  the asker, against the altar's bounds, with 60 cm for the puppet's lag), and the held time clock's press (run on the host's
  mirror of the asker's clock). Each is a held item's own use: the judge asks the asker's hand for it (the egg and a hand's food
  were eaten, so the hand's last; one leftover to each hold). A leftover naming a world food is refused unless that food is live
  on the host, or the host's own eat commit ended it for that slot (the last four are kept), of that kind and within reach of
  the asker.
- **Curio** (`prop_act_curio`, family 33, state kind 16, HostRun): an obelisk's waking at a step into its box and its freeing by a hook's pull
  past 350; a sky piece's capture, a water toy's flight; a sauce's pour, a varg's coal and water, a furfur altar's slots and
  waking (the host's bodies alone, refused on a client's copy). A wake is the host's own overlap with each player's body, told when its hum starts. A pull is not synced yet (tracker OBELISK-PULL-DRILL): a client's tie hands the real hook to the host, which pulls natively, and no tell follows; a joiner takes an obelisk's looseness from the snapshot. [?]
- **Critter** (`prop_act_critter`, family 34, state kind 17, HostRun): a duck's hops and quacks (counted on the host, quacked on every copy), a
  llama's scare, a dream plush's evil and its sphere (each machine's own player), a motion light, an argm's take, a radiant
  argem's and an unwise arir's feeds and slaps, a fillable pot's dirt, an Arg2's size, a crystal's ores left, a coal or iron vein's rolled scale and coals. A client's
  pickaxe hit on a radiation crystal, a quartz crystal or a vein is asked with the struck point and run on the host's copy, so the ore is
  the host's birth.
- **PictureName** (`coop/custom_picture/custom_picture_names`, family 35, state kind 18, HostRun, wanted): the custom picture a frame, a held poster, a
  held rug or a flag shows. A client's pick (the picker's apply) is cancelled and asked as op 1 and the first 8 bytes of the picture's id (or op 2, the clear);
  the host judges it against the rows it announced for the piece's list, writes and paints its piece, and the paint's POST tells every peer. The state is the piece's
  `filename` (0 to 60 printable ASCII bytes); a joiner takes it in the snapshot, a born copy at the birth drain, an unbound copy holds it. The record field is claimed
  on every peer, and the record the host awaits from a client is judged by the family. [?]

## A level building's own props

A bunkhouse door is a child actor: its parent builds it on every machine, so it has no element and no shared key. Its break is
the host's (`coop/props/child_prop_break`). The host watches `broken` and `comp_physicsImpact`'s `fireDamage`, and names the
door by class and portable key in `ChildPropBreak`; each client destroys its copy, and the loose door arrives as any birth
does. A client's swing goes as `ChildPropHitAsk`, judged as every swing is and run through the door's own `addDamage`.
The host replays the swing's line (`hit_judge::OnPiece`): the door must be the first thing it meets, within 25 cm of the
point, so a swing at a door that stands elsewhere on the host than on the swinger's machine is refused `[?]`. Only a swing
asks: a client's shot at such a door is lost, as before this lane. A joiner
builds the door again from the level, so at its world-ready it is told of every one broken in this world. Drill
`child_prop_drill` (arms `run`, `fire`, `alone`), reds `child_prop_break_off`, `child_prop_swing_ask_off` and
`child_prop_alone_wipe`. A client hears no break `[?]`.

## Who owns what

| State | Owner |
|---|---|
| a chest's `hasKey`, `opened`, `hasGold` and a hive's `hasBees`, `full`, `honey` | the host; the state kind is their only writer on every peer |
| a level building's own prop, whole or broken | the host |
| a hive reserved for a grant | the host, until its holder commits, aborts or leaves |
| a Ghezra/Multivoid family's state (a flag, a count) | the host; the family's state kind is its writer on every client |
| the item a grant takes (the bees, the jar) | its holder's hand, spent on the host at the commit |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `PropActRequest` | a client to the host | family 12 or 13, the prop's element id, the op in the first byte of the verb word (1 open, 2 gold, 3 bees, 4 honey); a kit family's byte (23 to 28), its op and its argument |
| `ChildPropBreak` | the host to all, and to a joiner | the class and portable key of a building's prop that broke |
| `ChildPropHitAsk` | a client to the host | the same name, the damage claimed and the struck point |
| `PropActReply`, `PropActCommit` | the host to the asker, the asker to the host | prop_act's own: granted or a reason (one is `Dead`), and the hive's commit; the answer of a host-run family may carry two bytes of its own (the office tape's outcome and the uses it has left, family 37) |
| `PropActState` | the host to all, or to one asker; a client to the host for kind 19 only (the health of a prop it authors, which the host judges and relays to the other clients) | the prop's element id, its family's kind, its own bytes of state (at most 200: the chest's one byte of flags, the hive's flags and honey), and whether it is a joiner's snapshot |

## The level's own things and the sandbox's tools

`coop/world/level_things` keeps a state for each thing of these kinds, by the hash of its place in the level: a dish's open base,
a street lamp, the footprint, the picture in the sky, a rock candle's flame, a wine rack's bottles, a warp box's tiles and gate,
the arcade's record. A client's own body of each is refused. The host looks at them ten times a second, sends a change
(`EventCue` 730) and sends all of them to a joiner. A client keeps the host's word and puts its copy right once a second, so a
word that came before the level did is not lost. A guest's use is asked (`LevelThingAsk`); the host judges the guest's body, its
reach (5 m) and its hand, and runs its own thing. The freezer's rustle, the unseen walker's place, the moving graffiti and the
gathered bones' skeleton cross as cues of their own.

`coop/props/tool_touch` carries chrome, another mesh, another prop's row, a ripeness and a temperature given to a shared thing
(`ToolTouch`). A guest's press is asked; the host judges it by the sight the other toolgun lanes share, makes it on its own copy
and tells everyone, and a joiner is told every touch that stands.

## Late join

At a joiner's world-ready edge the host sends every live chest and hive (`join` set), and the joiner's copies write them
with no transition played; a state for a copy not bound yet is held, the newest per prop, and written at its bind, and
dropped at a world change. A prop the host expresses after the world is ready with a state past its class's default is
told once. A joiner that arrives while a client holds a hive grant receives the state before the commit; the commit's
change then reaches it live.

## Snowballs and snowmen

A rolling snowball's action 4 makes a snowman and ends the snowball, so a guest's press is run by the host. The snowball's size
is an aspect: the machine that rolls it grows it, and the host judges a guest's report (the mover's alone, never smaller, at most
0.5 more). A snowman (`snowman_C`) is the host's world actor (`kWorldActorAllowlist`). A guest's growth of it by a bigger
snowball, its held rock, stick, cucumber or tin hat, and its break by its own blow are asked of the host, which checks its own
copy and its record of the asker's hand; another's blow on a guest's copy is dropped. Its stage and decorations are an aspect
told at each `upd`, and a joiner gets them in its snapshot; the copy in the host's save is refused at the guest's load
(`kHostBrings`, `coop/world/shared_births`), so one stands and not two. The host's save
is loaded before its session, so the host enrols what stands once its world has settled. A host alone plays them as single player `[?]`.

## Known limits

- A snowman's stage and decorations are not in the game's save: a loaded one is a bare base on every machine, as in single
  player.
- A decoration's item that a guest puts into a container between its ask and the host's answer stays in the container,
  though the host has spent it `[?]`.

- The swarm a honey take spawns is the collecting client's own copy's: no lane carries a wasp swarm yet `[?]`.
- A hive's `full` is not in its save record; a loaded hive is full again only by its rolls.
- The chest sets `hasGold` when its lid timeline ends (`op__FinishedFunc`); the chest family watches that end on the host, so
  the gold reaches every copy as a state and not only by the copy running the same timeline `[?]`.
- A sandbox tool's press on a thing with no element id, a wall of the level for one, stays on the presser's machine.
- The arcade shows each machine its own round; the record alone is shared.
- Not yet measured on the rig `[?]`: the chest and hive drill (`coop/dev/prop_act_verb_drill`) is the proof.

## Code map

| What | Where |
|---|---|
| the front end: queue, judge, reservations, HostRun and AtCommit applies | `coop/props/prop_act_host`, `prop_act_judge`, `prop_act_families` |
| the state engine: told states, snapshot, held states, births | `coop/props/prop_act_state` |
| the chest family | `coop/props/prop_act_chest.cpp` |
| the hive family | `coop/props/prop_act_hive.cpp` |
| the arir crate family (its alarm is the host's, its user leg the presser's) | `coop/props/prop_act_crate.cpp` |
| a rolling snowball's press and size, a snowman's growth, decorations, break and look | `coop/props/prop_act_snowball.cpp`, `prop_act_snowman.cpp`; drill `coop/dev/snowman_drill` |
| a building's own props, and their drill | `coop/props/child_prop_break`, `coop/dev/child_prop_drill` |
| a loose ATV wheel's dirt: a client's wash runs at once on its copy, what came off is asked of the host, summed to a hundredth and one ask at a time, and the dirt is the wheel's state | `coop/props/prop_act_wheel.cpp`, its drill `coop/dev/wheel_wash_drill` |
| the drill | `coop/dev/prop_act_verb_drill*.cpp` and its reds |
| Ghezra/Multivoid's families and what they share | `coop/props/prop_act_kit`, `prop_act_stock`, `prop_act_kitchen`, `prop_act_consume`, `prop_act_usedon`, `prop_act_torch`, `prop_act_hostact`, `prop_act_gadget`, `prop_act_touch`, `prop_act_self`, `prop_act_curio`, `prop_act_critter` |
| their drill (each family's arms in `prop_act_port_drill_<family>.cpp`) | `coop/dev/prop_act_port_drill*.cpp` and its reds (`config_registry_rows_dev_prop_act_port.inc`) |
| the level's own changing things, the sandbox's tools, and their drill | `coop/world/level_things`, `coop/props/tool_touch`, `coop/dev/shared_things_drill` |
