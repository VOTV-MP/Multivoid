# Prop verbs

A verb a client does to a prop whose state lives in the prop itself (a flag, a count, a fill) is the host's, family by
family: the host judges the client's ask, runs the verb on its own copy and tells every client the prop's state. The
first family is the treasure chest and the bee box. The identity, birth and drop of the props themselves are on
[props.md](props.md); a light's switch and the butter churn, which carry one prop's state each in a lane of their own,
are on [props-switches.md](props-switches.md).

## What the game does

The treasure chest (`prop_treasureChest_C`) takes its key when a `prop_treasureKey_C` touches its sphere (the key
destroyed, `hasKey` set), opens on action 4 when it has the key and is shut (`opened`, its sound and lid), and on action
7 clears `hasGold` and adds 5000 points to the balance with a hint. The bee box (`prop_beebox_C`) takes bees from a held
`bhive` on `playerUsedOn` (`hasBees`); while it has bees its tick runs `pollinate`, which half the time adds one to
`honey` and past 100 sets `full`; with an empty jar (`cleanjar`) held and `full` set, `playerUsedOn` destroys the jar,
puts a jar of honey in the player's inventory, empties `full` and `honey` and spawns a wasp swarm. Each ran on the
machine that did it: every player's chest and hive stood apart, and a client's gold added points to a balance the host
overwrites.

## How it works

A client's verb is refused where it enters (the chest's `actionOptionIndex`, the hive's `playerUsedOn`) and asked of the
host (`PropVerbAsk`), so nothing of it runs on the copy until the host's state comes back; the key's touch and the
hive's rolls are refused on a client outright (`coop/props/prop_verb_sync`). The host queues a sender's asks (a per-sender
queue at four a second, eight deep) and judges each as the switch lane and the churn do: the sender's world, its life,
the prop by element id, its reach of the prop from its puppet (an ask from a sender with no posed body waits up to 10 s),
then the prop's own state and, for a verb that takes an item, the item in the sender's hand.

The chest's open and gold are one verb each, run on the host's copy: the open with the sender's puppet as the player,
the gold by clearing it and adding the points to the shared balance, the hint raised in the asker's requester-feedback
scope so it shows for the asker alone. The hive's bees and honey hand an item across, so they are two-phase, as the
churn's pour and take are: the host reserves the hive for the asker and grants (`PropVerbState.granted`); the asker's
copy runs its own `playerUsedOn` for the grant, the bees or the jar leaving its hand (the jar of honey into its own
inventory), and answers whether the item went; only then does the host spend the item through the hand lane's record
(`coop/player/hand_spend`) and change its hive (a honey collection sends its wasp swarm from the host's hive). A reservation ends with its holder's answer or its leaving; a second ask
on a reserved hive, an answer from a peer that holds no reservation, and the host player's own use of a reserved hive
are refused.

Every change of a prop (a verb, the key's touch, the host's own play, a roll that moves the honey by ten) is sent to
every client when it differs from what they were last told (`PropVerbState`), and a client writes it and runs the prop's
own presentation (the chest's `Open`, `upd`). A refusal the asker could not foresee (out of reach, the prop's state, the
item, a reservation) is answered with the host's state, to the asker, and plays the game's `use_deny` there.

The lane is a core and its families (`coop/props/prop_verb_sync`, `prop_verb_*`): a family is a table of its classes,
how its state reads and writes and what a well-formed state of its kinds is, how the host judges each of its verbs and
answers, and its watches; the core holds the queue and the judge, the reservations, the sends and the joiner's snapshot.
A family whose state moves on the host by itself (a nest woken by a hit, a count its own tick runs down) is swept: the
host reads its props four times a second from the object index and sends a change, a prop's first reading only noted.
A sender holding a TV remote reaches any prop (the remote's right use runs the linked prop's own action). An op may
name no prop (its family judges the rest), take up to three argument bytes, reach further than the use trace,
or be judged at the receive edge when it is a stream the queue's budget would refuse.

| Family | Its props | Its state on the wire |
|---|---|---|
| `prop_verb_chest_hive` | the treasure chest, the bee box | above |
| `prop_verb_wasp_nest` | the wasp nest (kind 3), swept | 1 `active`: a client's copy turns its swarm cloud and buzz with it |
| `prop_verb_arir_crate` | the arir crate (kind 4), swept | 1 `alarm`: a client's copy sounds its alarm, and its end sound when it stops |
| `prop_verb_lamp_rune` | the arir lamp (5), the rune (6), the dodecahedron (7), swept | 1 `opened`, `active`, `isactive`: the lamp slides, the rune and the dodecahedron glow; a lamp's switch and a rune's grab are asked (ops 10, 11) |
| `prop_verb_obelisk` | the obelisk (8), the vaccine (9), the sky piece (10), the water toy (11), the sauce (12), swept | an obelisk awake and loose, a vaccine used, a sky piece's captures, a toy's flight, a sauce's drops; ops 12 to 16 |
| `prop_verb_duck_llama` | the duck (13), the llama (14), the dream plush (15), the motion light (16), swept | a duck's quacks, a llama's scare, a plush's evil, a light shown; a quack is asked (op 17) |
| `prop_verb_argm_argem_arir_pot` | the argm (17), the radiant argem (18), the unwise arir (19), the fillable pot (20), swept | an argm taken (op 18), an argem's feeds, an arir's feeds and slaps, a pot's dirt |
| `prop_verb_knife_altars` | the ritual knife (21), the furfur altar (22), swept; the rune altar | a knife's blood (op 19), an altar's slots and waking; a rune altar's check near the sender (op 20, no prop) |
| `prop_verb_pizza_slice` | the pizza (23), swept; the sliceable foods | its lid and slices (ops 21, 22); a food's slice (op 23) |
| `prop_verb_spatula` | any keyed prop | a spatula's flip (op 24), run on the host's copy with the asker's facing |
| `prop_verb_scuba_mask` | the scuba mask (24), swept | 1 a tank in it, its fuel in hundredths as the value |
| `prop_verb_vidcam_tripod` | the camcorder tripod (25), swept, its value a change | its three angles packed; a client's turn is asked with them (op 25, at the receive edge) |
| `prop_verb_brick_stack_roll` | the brick stack (26), the toilet roll (27), swept | its bricks or sheets; a roll's hit by a poo refused on a client |
| `prop_verb_banana_food_box` | a banana, a food box | an eaten one's leftover, made on the host (op 26, no prop when eaten from the hand) |
| `prop_verb_compost_bucket` | the compost bucket (28), swept | its level, and what it has gathered in thousandths; its freeze refused on a client |
| `prop_verb_varg_tio` | the varg (29), swept; the Tio | a varg's coal; a Tio's hit, counted on the host (op 27) |
| `prop_verb_copper_wire` | the copper wire (30), swept | its uses |
| `prop_verb_balloon_goose` | the balloons, the goose | a balloon tied to its nail on every peer; a goose's break, once, from anywhere (op 28) |
| `prop_verb_dirty_jar` | the dirty jar | its water refused on a client: the host's clean jar and the dirty one's end cross |
| `prop_verb_safe_arg2_takes` | the arg2 (31), the wire switch (32), the counted takes (33), the oil lamp (34), swept; the safe | an arg2's size, a switch's flip, a pie's or a shrimp plate's count (op 30), a lamp's fuel; a safe opened once (op 29) |
| `prop_verb_lambert_clock` | the table clock (35), swept, its value a change; the Lambert | a clock's alarm, asked as a client sets it (op 31); a Lambert heals each machine's own player beside it |
| `prop_verb_igp_boar` | the spooky pumpkin; the IGP, the gravity gun, the boar | a pumpkin's take (op 32); the others' microwave, tick and touch refused on a client |
| `prop_verb_soft_physgun` | the soft physgun | its tick and charge refused on a client's world copy |
| `prop_verb_gas_tank` | the gas tank (36), swept | its fuel; a client's fill of its can, the fuel taken (op 33) |
| `prop_verb_cookinator` | a shared cooking food | a cookinator's shot at it, cooked on the host (op 34) |
| `prop_verb_yogurt_keys` | the gamer yogurt (38), the librarian (37), swept; the car keys | a yogurt's open (op 37) and eat (op 43), a librarian's light (op 35); the car's alarm (op 36, no prop), its cue to every client |
| `prop_verb_zerog_disint` | a shared physics prop | a zero-g gun's and a disintegrator's shot on it, added on the host (ops 38, 39) |
| `prop_verb_disc_box` | the disc box (39), swept, its value a change | its sticks; a take or put (ops 40, 41) |
| `prop_verb_bunny_egg` | the bunny egg | its last bite starts the bunny on the host (op 42, no prop) |

## Who owns what

| State | Owner |
|---|---|
| a chest's `hasKey`, `opened`, `hasGold` and a hive's `hasBees`, `full`, `honey` | the host; declared the lane's fields of each class's save record, so a client's record intent never writes them (`coop/props/prop_record_claims`) |
| a hive reserved for a grant | the host, until its holder answers or leaves |
| the item a grant takes (the bees, the jar) | its holder's hand, spent on the host at the answer |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `PropVerbAsk` | a client to the host | the prop's element id and the verb (1 open, 2 gold, 3 bees, 4 honey), or the answer to a grant (5 and 6 the bees went in or not, 7 and 8 the honey was taken or not) |
| `PropVerbState` | the host to all, or to one asker | the prop's element id, its family's kind, its flags and value, a grant, and whether it is a joiner's snapshot |

## Late join

At a joiner's world-ready edge the host sends every chest and hive (`join` set), and the joiner's copies write them; a
state for a copy not bound yet is held, the newest per prop, and taken at its bind.

## Measured

`[V]` on three peers (`harness/autotest/autotest_prop_verb`, `prop_verb_drill`), each arm with its reds:

| Arm | Green | Red |
|---|---|---|
| `chest` | the client's open and gold asked once each and run on the host: its lid open, its gold gone, the shared points 5222 -> 10222, the client's copy the same | `prop_verb_gate_off`: FAIL, the client's open ran on its copy |
| `hive` | the bees and the honey each granted once and confirmed: the host's hive took the bees, then was emptied, the bees and the jar gone from the client's hand | none: its checks are the grant's, which `race` reds |
| `race` | with the client's bees grant kept unrun, a second ask refused as reserved and a wrong answer as no holder; the one grant ran and the host's hive took the bees | `prop_verb_grant_twice`: FAIL, the hive granted twice; `prop_verb_holder_off`: FAIL, the wrong answer ended the reservation and the host's hive got no bees |
| `far` | an open forged 1943 cm from the chest refused out of reach, the host's lid shut | `prop_verb_reach_off`: FAIL, the forged open opened the host's lid |

## Known limits

- A hive's `full` is not in its save record; a loaded hive is full again only by its rolls.

## Code map

| What | Where |
|---|---|
| the core: queue, judge, reservations, states, joiner | `coop/props/prop_verb_sync` |
| the chest and hive family | `coop/props/prop_verb_chest_hive.cpp` (`prop_verb_internal.h`) |
| the families' shared reflection helpers | `coop/props/prop_verb_helpers.cpp` |
| each later family | `coop/props/prop_verb_<family>.cpp`, as the table above |
| the drill | `harness/autotest/autotest_prop_verb.cpp`, `prop_verb_drill` and its reds |
