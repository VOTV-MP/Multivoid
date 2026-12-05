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

## Wires and their circuits

A wire (`wire_C`, an actor_save keyed actor) is drawn with the wire tool between two props, a building piece or another
wire's end, and its circuit is a pulse a frame: a battery, a button, a sensor or a spark calls the wire's `pass`, which
calls `wirePass` on the part at its far end and `pass` on the wire it feeds (a switch that is off stops that feed). A
wire existed only on the machine that drew it, and every machine ran its own circuits. Now (`coop/props/wire_sync`) the
host makes every wire. A client's drawing is taken down where its second end would attach (`attach_b` is refused and
the wire destroyed; the tool forgets its wire either way) and its two ends are asked of the host (`WireAsk`); the host's
own and every granted wire go to all as `WireBorn` with the save key it gives the wire (the game's `GetKey` hands one
back without keeping it), so the asker's copy comes the way every other peer's does. A client's cut is refused on its
copy and asked (`WireCut`). Only the host's circuits run: a client refuses every wire's `pass` and every part's
`wirePass`, and asks its spark (once, held, let go), its wire button presses and its wire switch flips (`WirePulse`).

The host judges each ask per sender (`wire_sync_judge.cpp`, the shape of `prop_switch_sync`'s): one `IntentQueue` per
kind in the sender's `PerSlotState`, served one head a frame at the lane's budget; a dead sender, a target that does not
resolve or is not the kind the ask names (a press of what is no button, a flip of what is no switch), a spark from a hand
holding none, and a target out of the sender's reach (`IntentTarget::ForClientIntent`, the use trace's 200 and the pose
pad; a drawn wire's second end, the one the release aimed at) are refused. A sender with no body on the host yet waits
at its queue head. A refusal is counted by reason, said once per sender per ten seconds, and answered: a switch's with
the host's state, a cut of a wire the host no longer has with that cut, and the ones the asker could not foresee with the
game's `use_deny`. A receive checks the payload's size, the sender's slot and every ranged field (a pulse's mode and
state, an end's kind, wire end and place) before it queues anything. A held spark runs on the host each frame until its
let-go, its holder's death, its target's loss or a hand that no longer holds a spark (the hand's own announcement).

A wire switch's `active` (its action 5 flips it and its sprite) is the host's: where its own flip ends on the host the
state goes to every peer (`WireSwitchState`), and a client's copy flips by its own action to match. The switch keeps
no save record of its own, so a loaded copy starts at its class's default, on. A joiner is sent, at its world-ready, every wire made and cut
this session, the parts on and every switch; a birth whose end is not bound yet, and a switch state for a copy not bound
yet, wait for the bind. The host sends the parts its circuits turn on and off (`WirePower`), and a client shows a bulb,
pixel, polarized pane, buzzer, laser, laser sensor or teleport beam (the orb is one) by running its `wirePass` while it
is on (the beam's teleport is refused on a client), and a jet's or turbine's flame and sound. Still the host's alone: a
piston's slide, a motor's turn, a magnet's pull and a gripper's grab move only the host's copies, and the wire gun's
shots and a teleport beam's teleport of a client's player are not carried. A wire saved before this build may have no
key a client shares, so a client's spark or cut of one does nothing.

`[V]` (the wire drill, `wire_drill`, three peers, client 2 joining after slot 1): each arm said PASS -- a client's draw
was taken down and made by the host with its bulb lit on the client; its cut, button press and switch flip were refused on
its copy, run on the host and followed; its spark, held spark and let-go lit, held and darkened the bulb; a joiner held the
host's wire, its lit bulb and its switch flipped off; six forged asks were refused by reason and nothing ran. Each red said
FAIL: the draw, cut, spark, button and switch asks off, the switch's state and the parts' power not sent, no join
snapshot, no judge. A 60 s idle of three peers logged no error.

`[V]` (on the fork's build, a fork-only probe, three peers): the host laid a battery, a button and two bulbs and drew a wire
from the battery to the second bulb, which lit on all three. Slot 1 drew a wire from the button to the first bulb (its
copy took the host's key), pressed the button twice (the host ran each press, and the first bulb lit on slot 1 and
slot 2) and cut the host's wire, which went from all three and put the second bulb out. Slot 2, joining after both
wires, found the first in its save and was sent the second.

A part is on for the clients while the host's circuit passed it within 300 ms or within its last four frames: a steady
circuit's passes came 110-220 ms apart on the rig (the 150 ms it had first blinked a jet's flame and a laser's beam off and
on for a client, 9 samples in 100). `[V]` (on the fork's build, a fork-only probe, host and slot 1): a battery's jet and laser
showed on, on slot 1, in all 99 half-second samples after they lit; a lit hydrogen balloon's burst, an explosive vehicle's
blast on impact and a wire dynamite's blast were three explosions on the host and three on slot 1.

`[V]` (on the fork's build, a fork-only probe, host and slot 1): a host battery fed each of the seventeen logic parts, each
lighting a bulb of its own, and six display parts; slot 1 showed the same parts on as the host at every sample for a minute
(the flipflop's, both gates', the route's, the sequence's and the laser receiver's bulbs, and the pixel, both polarized
panes, the buzzer and the laser sensor). The parts dark on both stay dark under a steady battery with nothing set (a not,
a switch, a reader with no disc). Not seen: the laser itself, which did not stand where it was laid.

## Welds, struts and glue

Each of these ties two props, and each was made on the machine of the player who made it, so the props stood tied
there alone. Now (`coop/props/joint_sync`) they are the host's:

- **A weld:** `weld_C.weld` (the welder's release, and the toolgun's weld tools) attaches prop A to prop B. A client's
  weld is taken down where it ends and asked (`WeldAsk`, both props and where the weld sits on each); the host's own
  and every asked weld go to all as `WeldBorn` with the save key, every peer welds its copies (the asker too), and a joiner
  is sent every weld made this session.
- **A strut:** the strut maker's release spawns a `prop_gst_C` between two ends and ties its two constraints
  (`attach`). A client's release is refused on its copy and asked (`GstAsk`, the ghost's place, turn and scale and both
  ends); the host makes it, the strut crosses as the host's prop, and its ends go to all (`GstTie`), a joiner every
  strut, so each copy is tied as the host's. A client's own `attach` is refused.
- **Glue:** a glue bottle's tick leaves a `gluePoint_C` where its nozzle touches, and two that meet tie their props. A
  client refuses the tick of every copy but the bottle in its own player's hand, which glues as the game does: a point
  it leaves on a prop is taken away there and asked of the host (`GlueAsk`: the prop and the point's place in its
  frame). Every point the host makes on a prop goes to all (`GlueBorn`), a joiner every one. A point on the level stays
  its maker's alone.

The host judges a client's weld, strut and glue point per sender (`joint_sync_judge.cpp`, an IntentQueue per kind): the sender
alive, the props it names here, the place it acts at (a weld's B, a strut's end B, a glue point) within its reach, and
the tool in its hand (the strut maker, the glue bottle). It runs the verb inside the asker's feedback scope; a refusal is counted by reason, said once a
while, and answered with the game's deny cue. None of these tools spends anything, so a refusal has nothing to give
back. A word for a prop copy not bound yet (a weld, a tie, a point) waits for its bind.

`[V]` (the joint drill, `joint_drill`, three peers, client 2 joining after slot 1): each arm said PASS -- a client's weld
was taken down and made by the host, the client holding the host's weld; its strut maker's release was refused on its
copy, the host made the strut and the client's copy was tied as the host's; the host's glue bottle glued a block, the
client held that one point and its own bottle copy glued nothing; a client's own bottle in its hand glued a block, the
point was taken away, asked and made by the host, one point on each; a joiner held the host's weld, its tied strut and
its glue point; eight forged asks were refused by reason and nothing was made. Each red said FAIL: the weld, strut and
glue asks off, the weld, tie and glue words not sent, a client's bottle copy ticking, no join snapshot, no judge. A 60 s
idle of three peers logged no error.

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
