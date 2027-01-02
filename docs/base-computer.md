# The base computer and the station's economy

## Purpose

The laptop and the money the station runs on: the shared balance, the upgrade levels, the laptop's
tab, its inbox, the shop orders and the delivery queue, the coin gun, the GPU mining rig, and the
floppy slot of a laptop or a signal server. Who owns each, how a client's purchase or order reaches the host, and
where the group's money can still be lost. These ride the replication engine and the host-owned
drone described in [devices.md](devices.md).

## How it works

### The balance

The host owns the balance. It watches the game's `addPoints` body at the script gate, the one writer
in a world, and broadcasts the absolute value once that body has run, when its world begins
and to a joiner; a client writes the host's value directly.
If no peer accepts a broadcast into its stream or backlog, the next tick retries the current value.
The wire is one-way. A client-to-host balance delta once existed with no bound, so any peer could
set the group's money to anything; it was retired whole rather than clamped
(`coop/world/balance_sync`). A client's own earnings are therefore not shared unless a lane
carries them as an intent.

### Achievements and advancements

Completing an achievement (kept in the player's own profile) or an advancement (kept in the save) pays its award
through `lib_C::addPoints` on the machine that completes it. A client's pay landed on its own copy of the balance
and was gone at the host's next broadcast. Each award is now paid once per save, whoever completes it first
(`coop/world/award_share`). A watch on `addPoints` reads the award's own function up the caller chain, whose index
names the entry. A client's pay is cancelled and claimed of the host, which pays the award of its own game table.
The game lists an entry in a save only from its first progress on, so the host looks a claim up in the table
(`list_achievements`, `list_advancements`), not in its own lists. An advancement the host's save already holds
completed was paid then.

The record of paid awards is a file of the save's own in the save's folder of stored players, and keeps step with the
world as they do ([players.md](players.md)): what was paid when the world was gathered is written when it is saved. A
host that quits without saving loses the points and the record together, a quicksave and a copy of the save take the
record along, a new save under a deleted save's name starts without it, and a save that takes another save's stored
players does not take it. While the record cannot be read the host's own award is paid and a client's claim waits; after
ten seconds claims and the host's own are paid from a list that lives for this session, and the file is left as it is. A
host alone pays and records its awards as ever, but for an award a guest has earned in that save: that one is paid
already.

As a pay joins that record while a guest is connected, everyone reads in the hint feed who earned it: the player's name, the
achievement's or advancement's name as each player's own game shows it, and the points. A duplicate, a host alone and a
player who has left say nothing, and a joiner gets no earlier line.

`[?]` `coop/dev/award_drill` (arms `achievement`, `advancement`, `save`, `busy`; reds `award_share_off`,
`award_table_off`, `award_record_off`, `award_save_off`, `award_owed_off`).

### The upgrades

The eighteen upgrade levels are one struct on the save, so they used to ride only the transferred
save and diverged in silence from the moment a level was bought. The host now polls the struct and
broadcasts it whole on any change, which catches every writer: the panel, the physical racks, the
transformer prop. A client applies what it is sent and repaints the rows it has open.

A purchase is an intent. A client's button is refused at the script-body gate, so it never debits
itself. A level row (the fifteen that buy a level): the host re-derives the price and the bounds
from its own table and its own level, charges the shared balance and republishes. A module row: the
host presses its own row of that index and the game's body decides the price, as a press at the host's
own panel does; a row the host's panel does not own is refused, and the sender is sent the host's
balance and levels. The rows have no identity of their own to name, so holding the laptop claim is
the sender's reach. The host asks exactly what the button asks, including the game's own
asymmetry: the balance is tested against the row's unaccumulated price and charged the accumulated one.

### The laptop's tab

The base laptop and every portable PC show one widget whose tabs are a switcher. The peer holding the
laptop claim reports its index after each tab change (`coop/interactables/laptop_tab`); the host checks
that the sender holds the claim and the index is one of its own tabs, writes it to its widget and sends
it on. A peer that does not hold the claim writes the switcher's index and nothing else: the game's own
tab call also binds that peer's keys to a remote drone. A joiner gets the host's index at its world-ready.

### The laptop's inbox

The laptop's messages -- the hash-collection task mails, the scientist and alien replies, the
mails an event or a caught signal produces -- are the same on every machine, and deleting one
deletes it for everyone. Every producer in the game funnels through one Blueprint-internal
function into the save's email array, and calling that same function on a receiver reproduces the
whole arrival at once: the stored row, the list entry, the ding at the physical laptop and the
tab highlight, with the date re-stamped from the synced clock.

Each peer keeps a shadow of the array and diffs it once a second. The array only ever grows at
the tail, so the diff is positional. A new row is broadcast by the host -- see below -- and a
removed row is broadcast by whoever deleted it, as the row's content HASH and never its index,
because a producer writes its own row before that row reaches anyone and two peers therefore hold
the same messages in different orders.

Writing a mail is the host's alone: nothing in the game authors a mail from a player action, so a
client that started producing them could only be a diverged simulation writing into everyone's
permanent inbox, and a client's append is dropped at the host rather than relayed. Deleting is
symmetric, because the only thing in the game that removes a mail is a player pressing the row's
delete button (`coop/world/email_sync`).

### Shop orders

A client's laptop order is entirely local to its machine: the game's order function queues it in
the client's own save and hands it to the client's own mirror drone. So on a client the order function's
queueing (`addOrderCart`) and its send to the drone (`sendShop`) are refused at the script-body gate, and
the order goes to the host as an intent naming each item's shop row and nothing else, read from the
function's own parameter at its entry; the host prices the row from its own
store table, checks its own balance, rolls its own delivery time, commits through the game's own
order function and charges (`coop/items/order_sync`). An order a world event makes on a client (the
daily delivery, a gift) is not sent: the host's copy of the event makes it. A refused order comes back with a reason, and the refused items
are put back in the client's cart, because the game's own affordability gate runs before the cart
is cleared while the refusal arrives after. This is the reference intent lane: the intent used to
carry a client-chosen price, and every client shopped free.

The intent names a shop ROW, not an object class, because a class cannot name an item: the game's
473 shop rows map onto 368 distinct classes, and `prop_C` alone is shared by 50 of them, so 112
rows have no unique class. The row name is the shop's real identity, and the game stamps it into
each generated store entry, so a forwarded order already carries it.

The host's price comes from the game's own `list_store` table, read two independent ways -- a walk
over the row map, and a fully reflected column read that needs no layout knowledge. They are
compared, and a single disagreement invalidates the whole catalog: the host then refuses client
orders outright rather than charge a number it cannot vouch for. Setting
`VOTVCOOP_STORE_CATALOG_BREAK=1` makes the walk read the wrong field on purpose, so that refusal
can be seen firing before it is trusted (`ue_wrap/world/store_catalog`).

The delivery queue is the host's. Each change to it -- an order queued, the delivered one taken off --
goes to every client as the laptop's own queue functions run, and a client's queue follows through
the same functions (`coop/items/order_queue_sync`). A shop item travels by its row; an item a world
event built outside the shop has no row and travels by its class, and by the list_props name a generic
prop carries in its asProp (the daily delivery's reel case), rebuilt in the one shape every such builder
makes. A change waits, in its place, while the client's laptop, its shop catalog or the engine's name
conversion is not ready yet; an item the client can never build is left out, down to an order of no
items that still keeps its place, so the host's next delivery takes the same order off both queues; and
a change counts as applied only when the queue moved by exactly one.

### The coin gun

Shooting a prop with the coin gun sells it: the game destroys the prop and mints coins whose
material is their denomination. A client's shot sells nothing on its own machine: a watch on
`lib_C::sellObject`, inside the gun's shot, cancels it with "not sold" and asks the host, naming
the prop by key and numbering the ask. The host resolves the prop in its own world, prices it from
its own copy, mints through the sell function of the coin gun in the seller's hand (the host's
mirror of it) and ends the sold prop on every machine, the seller's too; a sale it refuses leaves
the prop where it stands. A prop another player holds, hooks or has reserved, a shot with no coin gun
in the seller's hand on the host's side and a dead player's shot are refused. A second shot at a prop whose
answer is awaited asks nothing, and an ask with no answer in 10 s ends. A sender has a budget of
sales. The coins are host-owned world actors that the event-actor mirror carries, and whoever's
body trips one on the host credits the host, a client's puppet included (`coop/items/coingun_sync`).
The answer carries the price, or why nothing was minted, and whether every coin was bronze; the
seller hears the coin slot and earns the bronze-coins achievement as the game gates it. [?]

For host-owned coins, the client's overlap and E-press entries both forward a collect intent and
cancel local credit and destruction. A refused request or failed send leaves the coin available
for retry without a phantom balance.
`[V]` `.github/ci/coingun_collect_drill.py` executes the production E-press callback against isolated
boundaries; real-client collection is a separate acceptance check.

### The GPU mining rig

A mining rig (`prop_miner_C`) counts its slots, GPUs and coolers in its own fields: a held scrap metal, GPU or cooler used
on it runs its `upgrade`, which counts one more and repaints it, and the item goes. Its tick mines points while it is
powered and cools its heat, and its claim (action 4) pays the points into the balance. Each ran on the one machine, so a
rig one player filled stood empty for the other, and each copy mined its own points (VOTV-MP/Multivoid issue 43). The
rig is the host's: a client refuses its tick and its fire (`fireDamage`, which spawns its debris and loose GPUs, so
the host's burning rig is the one that throws them). A client's use runs on its own copy, which spends the item from its
hand, and is asked of the host (`MinerIntent` op 2); its claim is cancelled and asked (op 3), since a claim run on a copy
pays only that copy's view of the balance. The host judges each ask as it arrives: the sender's budget (4 uses at once and
2 a second, 2 claims at once and 1 a second), its hand (the hand lane's last announce, read by the hold name the rig's own use reads: a GPU bought or spawned is a
plain `prop_C` named `miner_gpu`, spent from the class the hand holds; and the one use a hold has), its
world, its body and the rig within its reach (6 m); it runs its own rig's `upgrade` or claim, the rig's hints going to the
asker, and answers with the reason (`MinerState` op 1; an ask past the budget is not answered). A claim of a rig that is
unpowered or holds no points pays nothing and is answered as the game's refusal. A use it refuses after the item was paid
gives the item back beside the sender (above the rig when the sender's body does not read), at most 2 at once and 1 a minute
per sender, and any refusal sends the host's state of that rig to the asker, which overwrites what the asker's copy did.
The host sends each rig's counts, powered flag, points and heat when they change (the points and heat alone at most once
a second) and to a joiner at its ready edge (`MinerState` op 0); a client writes them and repaints through the rig's own
`upd` and `plugged`, and a state for a copy that is not there yet waits, the latest per rig, until the copy binds. The store
sells the rig, so it travels through a hand and the record lane carries its counts at a drop: the host takes a client's
record for a rig only when the sender's own drop awaits it and every number is in range (the points at 512 at most),
and sends its own state back to the sender otherwise (`coop/props/miner_sync`) `[?]` until the rig proof. A client's own fire on its copy is cancelled, and fire
itself stays on every peer separately.

### The floppy slot

A laptop and a signal server hold a disc the same way: inserting one moves its type, its remaining
writes, its data rows and the JSON of its whole save struct into four fields of the device and
destroys the actor, and ejecting one spawns the disc back from those fields. The four are one
concept with one owner, and they are state, not an event: the host holds every device's slot, each
peer polls its own devices once a second behind a digest that reads the raw field bytes, and a peer
whose own game changed a slot sends the host the outcome as a claim. The host applies it and answers
with the canonical, which is also the acknowledgement (`coop/interactables/floppy_slot_sync`).

The laptop also edits the files of the disc it holds, which its file quad carries as edit scripts
(`coop/interactables/laptop_buffer_sync`). So the laptop's slot is watched for which disc it holds
alone: the rows and the writes travel with a change of that and are the quad's between two. A
canonical naming the disc a laptop already holds leaves its files alone, and the slot lane primes
the quad at each change it takes -- a claim sent, a publish, a canonical written -- so an edit made
after it is the quad's to send, even one made before the host answered the claim. The host counts
each change of the laptop's disc; the quad's batches and canonicals carry that count on the slot's
lane, a batch made on another disc is answered with the canonical instead of applied, a canonical of
another disc is dropped, and neither end applies or sends one while its own change of the disc waits
for the other.

Two players can fill one slot inside one poll, and an insert destroys its disc's actor, so each disc
is held by a slot or a claim and nowhere else. The host's slot keeps its first disc, as the game's own
busy rule does for a second local insert: a claim naming another disc than the holder (by its save
key; a record with none is compared whole) is refused and answered with the holder's canonical, and a
claim for the holder's own record changes nothing (one for its disc with other rows updates them). The peer whose disc lost takes it back out through
the device's own eject, the box's out-timeline or the laptop's (a laptop still sliding its last disc in
ejects when that insert's timeline ends), and writes the canonical when the eject's timeline finishes.
Until then its slot is the eject's: the poll skips it, a newer canonical replaces the one waiting, and
a device destroyed or a world change drops it. The peer's disc is never written over: an eject that
cannot run yet (the finish watches not live, or the game's eject did not take) is held and retried
each second. The ejected disc is a prop that peer authored, so it reaches
the others by the birth channel below. The host keeps no state for any of it, so a peer that joins or
leaves mid-eject is given the holder's slot and nothing else. `[?]`

Emptying a slot writes only what the device's own eject writes -- the type and the rows. The eject
runs in two phases: it clears those two, and about a second later, when the carrier's timeline
finishes, the deferred spawn reads the remaining writes and the save JSON to rebuild the disc.
Anything that zeroes those in between hands the player back a blank disc under a new identity.

A disc a peer ejects reaches the others through the ordinary birth channel: a client's own fresh
prop spawn is not broadcast, so its device's eject is reported to the host, which authors the disc
and broadcasts it like any other world prop. Three other lineages travel that way, and all three
are born into a hand and spawn inert on the host until the holder's pose stream drives them; a
disc is not held by anyone, so it falls on the host instead. Either way the disc's files and
remaining writes travel as its save record behind the birth; a disc the host ejects gets its record
from the host's finish-spawning drain, since the eject fills the disc in after the finish call
([props.md](props.md)).

The laptop's slot crosses as one blob, and the save JSON carries the rows a second time, so a disc
with a few dozen rows is kilobytes: an `sv.request` row costs 1.6 KB, and a disc holding all its 32
writes of them about 50 KB. The blob is held to the ceiling the server slot uses, what one blob
carries, and refused whole past it, never cut: a cut JSON is one the receiver's own eject cannot parse, and the disc it
hands back comes out blank under a new key. The laptop keeps at most 31 rows in the slot itself
(`ui_laptop.updFloppy` trims `floppyData`); the JSON keeps all of them.

A device takes a disc by two entries, and only one of them is a player. Pressing E with a disc in
hand is deliberate, happens on one machine, and the slot carries its outcome. The other is the
hitbox reporting whatever touches the slot -- and an eject spawns the disc INSIDE the box it came
out of, which the Blueprint handles by turning that device's own hitbox off for a moment. In single player
the only birth that can land in a slot is that eject, so guarding the one box is enough; in coop
the disc is also born on the other machine, in a box whose hitbox nobody turned off and where
nobody ejected anything. So the rule sits on the disc rather than the box: a disc is in transit for
a moment after it materialises, and no device swallows one in transit, on any peer. The window is
anchored at the disc's own appearance on each machine, so both peers run one rule against one local
event and neither waits on a message; when it lapses, the native rule simply resumes.

The window is one number for every device, because the mark is on the disc and a disc does not know
which slot it came out of. It has to clear the frame or two the hitbox entry needs to fire, and it
has to end before the device that ejected re-enables its own hitbox -- re-enabling a collider
re-reports every body already inside it, which is how the game re-takes a disc still sitting in the
slot, and that report comes once. The two devices disagree on the pause: a signal server waits a
second, a laptop half of one. The window is set under the shorter of the two, so neither device's
own re-take is touched and an ejecting peer behaves exactly as it does in single player.

The hitbox also takes a disc another peer is holding. That peer's pose drives this machine's copy
of the disc, and bringing it to the slot brings the copy into this machine's copy of the slot, so
the watching peer would insert it too and claim a second insert of one disc. The entry refuses a
disc under another peer's hold on every peer; the holder's own insert is the one the slot carries.

### The ATM

A client's ATM used to work on its own copy of the balance only, so the shared balance and the bills did not
agree. Both verbs are the host's now (`coop/items/atm_intent`). The ATM's own withdraw is cancelled on a
client, so its copy is never busy and spawns no bill, and its `list` (the screen's counts) is asked of the
host (`AtmAsk`); the screen's own debit on the client is cancelled, since the host takes the price. A client's
bill used on the ATM is cancelled and asked too, and stays in its hand until the host answers (`AtmAnswer`).
The host serves each asker's asks from a bounded queue: the asker's world is ready (an ask that comes before
it waits), its player alive and the ATM within reach (`IntentTarget`). A withdrawal is priced with the host's
own screen against its own balance, and the list must be the host's (its length and a hash of its names); the
host takes the price and runs the ATM's withdraw, so the bills are the host's props, which the ATM throws out in
front of it for the client to take. The ATM's lines, the late "ATM finished" included, show on the asker's screen.

A deposit is agreed, then destroyed, then paid. The host judges the bill its record of the asker's hand held as
the ask arrived, once for each hold, and only agrees; it also reserves one unit of that bill's name from its count of
the asker's money items (below), and refuses a bill it counts none of. The guest destroys that bill if its hand still
holds it and says which (`AtmAsk` `Spent`, sent again at the next tick when it could not go); a bill put away or
dropped meanwhile is kept, pays nothing and gives the unit back. On a
destroyed bill the host takes the unit and runs the ATM's own deposit for the guest's puppet, and credits the agreed price if the
ATM or the body is gone or the balance did not rise. A guest who leaves between destroying a bill and the host
hearing of it loses that bill's points. A refusal is counted by reason and answered with the host's balance, or
with a deposit's refusal, and the asker hears the game's refusal sound for an ask the host judged.

`[?]` `coop/dev/atm_drill` (`atm_drill=withdraw|deposit|twice|forge|stow|busy|short`, `rig: VERDICT atm`; reds
`atm_intent_off`, `atm_spend_off`, `atm_list_check_off`, `atm_pay_at_grant`, `atm_busy_off`, `atm_short_off`).

### The money a guest holds

A guest's money items stay in its own game's bag and hand. The host counts them per player and per name
(`coop/items/money_counts`): what its own world saw the player take adds to the count, and what the player gives up
through the host (a deposit, a vending coin, a drop, a dropped container's contents, an item it holds that the host
has no copy of, a put into a container) leaves it. What the count holds none of does not pay and does not enter the
host's world: the ATM and the vending machine refuse with the game's refusal sound, as a put does, a drop stays in the
guest's own game alone, and a dropped container's uncounted money is left out of the host's copy. A player the host's
rule lets use the spawn menu or the cheat tools is not refused a drop, a dropped container's contents, an item it
holds or a put. The count stands beside the player's stored profile, in the same file; a joiner's starts where the
host hands the profile over, from the stored count, or for a file written without one from the money records of the
stored profile. It ends when the world changes. A host with no guest runs none of it `[?]`.

`[V]` by `coop/dev/money_drill` (`money_drill=ways|restart`, `rig: VERDICT money`; `restart` with the rig's rehost; reds
`money_counts_red=open|nofield|noback|keep_reserved|flat`), and by `vending_drill=staged` for a coin the host never saw.
`[?]` A bill a vacuum takes or a kerfur hands over is counted by the same judged take, by reading. The game's
`addPropToPlayer` puts a thing into the bag past every seam; its one caller gives a snowball.

### The loose parts

The base computer's case, keyboard, mouse, speaker and ZIP slot are loose props that the game builds as
child actors of the computer, and they are the same for every player: carrying, letting go, throwing, a
swing, a push by a player's body and a blast reach the others as they do for any other prop. The computer
asks for its keyboard and mouse beside it before a player may sit down, so a mouse carried off is missing
for every player.

A child actor's own key is minted per machine, so each machine computes the same key for each of the five
from the computer's key and the part's component name, and writes it on its own copy: `nc_` and 16 hex
digits. The host writes it and enrols the parts when a player joins; a client writes it when the host's
row for a part arrives and again before its join's sweep, and binds that row to its own copy by the key. A row whose key matches no part is
refused, never matched by position and never spawned. Only these five parts of this one computer are
named; every other child actor stays each machine's own. The game refuses the hacksaw and the coin gun on a
child actor, for the host too `[RD]`. A guest can end a part by neither of them, nor with the remover: the host
refuses each (`coop/props/named_child`) `[V]` by the drill `pc_parts_drill=run`. The host can, as in single
player, with the remover or by dropping it into the big garbage bin; the part is then gone for every player, and
a joiner's own is swept when its world settles `[V]` by the drill `pc_parts_drill=gone`. A part that comes back
out of the bin is a loose prop, no child of the computer: the host gives it a new key and it is a prop like any
other `[V]` (the same drill). The next load of the save builds the computer with all five again, as in single
player.

A part at rest is held on a guest's screen at the pose the host's stands at (`coop/props/copy_lock`). A part that
wakes on the host with no hand on it, by a thing thrown at it or a support that leaves, is followed by the host until it
rests, and the guest's copy moves with it (`coop/props/part_wake`) `[V]` by the drill `pc_parts_drill=woken`.

The five are tied to each other by their cables, and the host's bodies do not always fall asleep: five that stood home
and still after a reset stayed awake for the 100 seconds they were watched, which body kept them awake is not known. The
host's rows stay open as long. The copies stand right and can be taken; a still row says its pose once a second, and the
host sent 59 to 62 packets a second then, as with no row open.

The settings screen can reset the computer, which puts the five back at their places. The host performs it:
a client's own reset is refused on its machine and asked of the host, which runs the game's function for it, and
after that run, or the host's own, each part it moved streams until it rests. A part in a player's hand stays
with its holder (`coop/interactables/laptop_parts_reset`) `[V]` by the drills `pc_parts_drill=run` and `=resets`.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| the balance | the host | one-way, absolute, on change |
| a GPU mining rig's slots, GPUs, coolers, powered flag, points and heat | the host | on change, the points and heat alone at most once a second; a client's use of an item and its claim are intents the host judges |
| the upgrade levels | the host | the struct whole, on change; a purchase is an intent |
| an achievement's or advancement's award | the host | a client claims the entry by name; the host pays its own table's award once per save |
| an order | the client names the row; the host performs and prices | an intent |
| a coin gun sale | the client names the prop; the host prices, mints and destroys | an ask; the client sells nothing itself |
| an ATM withdrawal or deposit | the host prices, takes or pays, and runs the ATM | an intent; a deposit is agreed, then paid on the asker's word |
| a device's floppy slot | the host | a 1 Hz digest-gated poll; a peer claims the outcome of its own insert or eject, and the host's canonical is the answer |
| the reset of the computer's loose parts | the host | a client asks, the host performs; the parts it moved stream until they rest |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `LaptopTabReport`, `LaptopTabState` | the claim holder to the host; the host to the other clients | the switcher's index |
| `PcPartsResetIntent` | a client to the host | a reset of the loose parts asked for in the settings; one zero byte |
| `BalanceSync` | the host to all | the absolute balance |
| `MinerState`, `MinerIntent` | the host to all, an answer to its asker alone; a client to the host | a rig's GPUs, slots, coolers, powered flag, points and heat, or the host's answer to an ask; a client's use of an item or its claim |
| `AwardClaim` | a client to the host | an achievement or advancement the client completed: its kind and name |
| `AwardPaid` | the host to the clients | who earned an award's points: the player's slot, the kind, the points and the entry's name |
| `UpgradeLevels` | the host to all | the eighteen levels, whole |
| `UpgradeIntent` | a client to the host | the panel row's index, whether it is a level row or a module row, and whether it is a buy or a sell |
| `OrderRequest`, `OrderRefused` | a client to the host; the host to one client | the items by row; a refusal and its reason |
| `OrderQueue` | the host to all | a change to the delivery queue: a reset, an order queued (its items by row or by class), the first one taken off |
| `CoinGunSell`, `CoinGunResult`, `CoinCollect` | a client to the host; the host to one client; a client to the host | the prop's key and the ask's number; the outcome; a coin the client tripped |
| `AtmAsk`, `AtmAnswer` | a client to the host; the host to one client | an ATM's place and a deposit's number or a withdrawal's counts, or the word that a bill was destroyed; a deposit's grant or refusal |
| `FloppySlotState` | a peer to the host with a claim; the host to all with the canonical | one device's slot, or a set of them -- the server boxes' and the laptop's: the type, the writes, the rows and the save JSON, and the laptop's generation |

## Late join

The balance is sent to a joiner at connect. The ATM sends nothing at the join: a withdrawal's bills are the host's
props. The record of paid awards stays on the host. The delivery queue goes to a
joiner as a reset and then every queued order, and the joiner ignores the queue's changes until that
reset arrives.

Every device's floppy slot goes to a joiner at the same edge, an empty one as much as a full one:
the joiner's world came from the host's save file, which coop stops the game refreshing, so it knows
nothing the host has done since. The laptop's file quad follows the laptop's slot on the same lane
and under the same count, so the joiner takes the disc before its files, and a set the transport
refused is sent again with the quad behind it.

The inbox rides the joiner's save transfer, so it arrives whole. A mail written during the 30 to
60 seconds the joiner spends loading is in neither that save nor any later diff, so the host
captures the array at the instant it hands over the save and sends the difference on the joiner's
ready edge -- once per slot. A mail or a delete that arrives before the joiner's world can take it
waits in arrival order and is applied once the array settles, and nothing else the joiner receives
waits for it. The settled world is asked about each row once; one it refuses is dropped with a line
in the log.

## Known limits

| Limit | Evidence |
|---|---|
| A guest who walks into a part of the computer, or into a thing still moving or creeping on the host's side, does not shift it; the guest can still pick it up, and collect it. The host's body shifts both | `[RD]` `coop/props/copy_lock` |
| A thing thrown at a resting part of the computer bounces off it on a guest's screen | `[?]` the guest's copy is held where it stands (`coop/props/copy_lock`) |
| Something somebody rides, something stuck to another thing, or something with a moving skeleton cannot be taken in hand or sawed by a guest while it still moves on the host's side | `[?]` such a copy is not locked, it is parked (`coop/props/prop_park`) |
| A part of the computer a guest hits, where the host refuses the hit, is held by nothing on that guest's screen and can drift there until the host's copy next moves and rests | `[RD]` `coop/props/copy_lock` |
| A guest who drops any prop into the big garbage bin ends it for the others too | `[RD]` a destroy of a tracked prop crosses as the game makes it |
| After a reset from far off the case or the ZIP slot now and then comes to rest off its place, 60 to 126 cm seen, for a guest and the host alike. Both are seen so without a guest too | `[V]` `pc_parts_drill=alone`, with the mod loaded |
| A thing that keeps creeping takes one of the 32 places the host follows at once, until it comes to rest | `[?]` `coop/props/prop_drive_host`, a row ends on sleep |
| Map-placed coins are not enrolled as host-owned world actors. Their local collection can temporarily credit only the client until the host's balance changes | `[RD]` `coop/items/coingun_collect` leaves non-mirrored map coins native |
| A coin mirror whose host coin is already gone is not cleared by a press: the press forwards, the host finds nothing to collect and answers nothing, and the mirror stays until the world actor's destroy removes it | `[RD]` `coop/items/coingun_collect` cancels the press and the host's unresolved branch only logs |
| A client's earnings from a chest reach only its own machine and are erased by the host's next broadcast | `[V]` `coop/world/balance_sync` is one-way |
| An achievement the host completed while playing without hosting is in no record, so a client who completes it later is paid for it | `[RD]` `coop/world/award_share`; an advancement is in the save and is not |
| A slot change reaches the other peer on the next poll, so up to a second plus the round trip. A player who reaches a box inside that window acts on the slot as it was: an eject of a disc the other peer has just inserted answers "No floppy disc in the slot" and is not retried. A client's insert into a slot the host has just filled is refused when the claim lands, and the client's disc comes back out of its slot as a world prop | `[V]` the lane polls at 1 Hz (`coop/interactables/floppy_slot_sync`); a faster poll would narrow the window rather than close it. `[?]` the refusal and the eject-back, until the disc race drill is run |
| A peer that ejects a disc and inserts another inside one poll reads to the host as two discs contesting one slot: the claim carries the outcome, not the disc it replaces, so the ejected disc stands twice | `[?]` the host cannot tell this from a race (`coop/interactables/floppy_slot_eject_back`); the root is a base key on the claim, a wire change |
| A stale empty claim, sent before the claimant saw another disc land, empties the holder: the fix carries the base key on the claim, a wire change | `[?]` an empty claim is the only way an eject crosses, so the host applies it against any holder (`JudgeClaim` in `coop/interactables/floppy_slot_eject_back`) |

## Code map

| Concept | Files |
|---|---|
| the laptop's tab | `coop/interactables/laptop_tab` |
| the loose parts | `coop/props/named_child`, `coop/props/copy_lock`, `coop/props/part_wake`, `coop/interactables/laptop_parts_reset`, `ue_wrap/devices/laptop` |
| the GPU mining rig | `coop/props/miner_sync`, `ue_wrap/actors/miner`; `coop/dev/miner_drill` |
| the floppy slot | `coop/interactables/floppy_slot_sync`, `coop/interactables/floppy_slot_eject_back`, `coop/interactables/floppy_slot_wire`, `coop/interactables/laptop_buffer_sync`, `ue_wrap/devices/floppy_slot`, `ue_wrap/devices/serverbox`, `ue_wrap/devices/laptop` |
| the inbox | `coop/world/email_sync`, `ue_wrap/world/email`, `coop/session/join_seed` |
| the economy | `coop/world/balance_sync`, `coop/world/award_share`, `coop/items/order_sync`, `coop/items/order_queue_sync`, `coop/items/coingun_sync`, `coop/items/atm_intent`, `coop/items/money_counts`, `coop/interactables/upgrade_sync`, `ue_wrap/world/economy`, `ue_wrap/world/awards`, `ue_wrap/world/order_economy`, `ue_wrap/world/store_catalog`, `ue_wrap/world/upgrades` |
| tests and probes | `coop/dev/award_drill`, `coop/dev/order_selftest`, `coop/dev/floppy_selftest` |
