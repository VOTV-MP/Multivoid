# Light and hot plate switches

A lamp's, a wall light's, a spotlight's, the beacon's, the hot plate's and the smoke alarm's switch are the host's on
every peer, with the hot plate's heat level, and a client's press of one is asked of the host. So is the butter
churn's milk, crank and butter, and a custom picture's file name (both below). The identity, birth and drop of the props
themselves are on [props.md](props.md).

## What the game does

The desk lamp (`prop_deskLamp_C`), the floor lamp (`prop_floorlamp_C`), the wall lights (`prop_lightIntWall1_C`, and
`prop_lightIntWall2_C`, which inherits it) and the hot plate (`prop_cookingPad_C`) flip their own `active` from their
radial action or their right click and run `upd`, which shows the light, the glow or the heat for `active` and the
cord's power together; the cord's plug and unplug run `upd` too, and a wall light also flips on a wire's pass. The hot
plate's switch is its action 8, and its action 5 steps its heat level `power` from 0 to 4 and runs `upd`; its tick cooks
the food on it while it is powered and on. The spotlight's head (`prop_spotlightHead_C`) flips `active` in
`toggleLight` and runs `upd`; the tripod spotlight (`prop_spotlight_C`) is a prop of its own that carries its head as a
child actor, its `lighhead`, which names the tripod back as its `tripod`, and its menu's "use" ends in the head's
`toggleLight`. The beacon (`prop_beacon_C`) sets `isActive` through `open`, which its action and its right click both
call and which also lights its radar point. The smoke detector (`prop_smokeDetec_C`) sets `isActive` through
`alarm(activate)`: its once-a-second timer runs `check`, which sounds it when `checkFire` finds a fire in its sphere,
and its action 5 silences it. The arir lamp (`prop_arirLamp_C`) flips `opened` in its action 4 and runs `open`, which plays its
timeline toward `opened` (it slides open or shut); its `inst` snaps the timeline there. No lane carried any of these, so each
peer's press was its own.

## How it works

The switches are the Switch family of `prop_act` (`coop/props/prop_act_switch`, wire byte 14, state kind 3). Every one of
those bodies ends in `upd`, `open` or `alarm`, which the script-body gate watches by name, class-declared, at their end.
The host tells each change through the state engine (`PropActState`, `coop/props/prop_act_state`): the prop's element id
(a spotlight head's tripod's), and two bytes, whether it is on and the hot plate's level; the engine sends it when it
differs from what the clients were last told. A client's press is cancelled where it enters (the action menu's function,
the lamps' right click, the head's `toggleLight`, the beacon's `open`) and asked of the host (`PropActRequest`) as the
state it wants, so nothing of it runs on the copy until the host's state comes back; a second press before the answer
asks for the state past the first, and the newest ask's answer is the one taken. The arir lamp's copy takes a live state through
`open` (the slide plays) and a joiner's through `inst` (the snap), and its press plays no click `[?]`. The host queues a sender's asks (8 at
most, 4 a second) and judges each: the player is not dead, the prop's element is live, and the
sender's body, once it has taken a pose, is within the use trace's 2 m of the prop's bounds plus the allowance for a
lagging pose. It then switches its own copy through the prop's own body (the fields written and `upd` run, or
`open(condition)`), whose end tells every client. A refusal reaches the asker as the game's own refusal (a hint and the
`use_deny` cue) and the asker is sent the host's state, and its copy shows the host's. An ask for the state the host
already has is answered with the host's state to the asker alone, and one whose body changed nothing (the beacon's `open`
while it animates) is refused. A switch is toggled beside a hold or a reservation: the host carrying a lamp, a hook pulling it or
another player holding it does not stop a press, which moves nothing. A press on a switch with no shared element id is cancelled
and said once, never run on the copy alone. A client takes a state through the same
body, and holds the newest state per prop whose copy is not bound yet, or whose body did nothing, until it is taken: the
tripod's head is made in `initSpotlight`, whose end writes the state held for the tripod, and a beacon that did not take
a state is offered it again at its next `open` and then for five seconds at a quarter second `[?]`. The desk lamp's, floor
lamp's, wall lights', spotlight head's, tripod's, beacon's and arir lamp's save records carry the switch too, at the first bool of their
own level; the family declares that bit as its own on every peer, so a record never writes it (the rest of each record,
the desk lamp's neck aim and the tripod's angle, is the record lane's). The hot plate's record carries no switch. The
shape is MTA's: the server judges a client's change to a synced element and sends the authoritative value back.

The oil lamp (`prop_lamp_C`) is one of the family's switches: its action 4 flips `active` and runs `upd` while its `fuel`
lasts, and the host refuses an ask to light a dry lamp. A copy's `fuel` is not carried after its birth, so a copy that
is dry goes out again by itself `[?]`. The blinking lamp (`prop_lamp_blinker_C`), of the same class, is left to its own
timer. The switch drill's `oillamp` arm, with its red
`prop_switch_oil_lamp_off`, is its proof, not run yet `[?]`.

A TV remote (`prop_tvremote_C`) runs the action of the prop it is linked to from anywhere. The link is the remote's own
`objectKey`, which its left click writes while it is held, so after that click the holder's hand record is sent again. The
host takes a switch press from out of reach when the sender's hand holds a remote whose record names the target's key. The
link is the guest's word: a false one gains a switch used from afar. A spotlight head on a tripod is asked as the tripod,
whose key the head's link does not name, so such a press stays within reach. The `remote` and `remote_other` arms of the
switch drill, with their reds `prop_act_remote_reach_off`, `prop_act_remote_resend_off` and `prop_act_remote_key_off`, are
its proof, not run yet `[?]`.

A client refuses the smoke detector's own `check`, since the fires are the host's (each refusal is counted, the first is
said), and may only ask it silenced: a press asks it off whatever the copy reads, and an ask to sound it is refused.

## The butter churn

The butter churn (`prop_butterchurn_C`) takes a held milk carton poured on it (its `playerUsedOn`: the carton destroyed,
`milkPercent` 100), is cranked by its action 4 (`speed` raised, its tick on), turns the milk to butter in its own tick
(`hasButter`), and its action 7 puts the butter in the taker's inventory. Each peer ran that alone, so a client's churn
made butter on its machine only and two players could each take one. It is the host's, as two families of prop_act
(`coop/props/prop_act_churn`): a client's crank, pour and take are cancelled where they enter and asked of the host, which
judges them as prop_act judges any verb (the sender's reach of the churn, a body that has taken a pose, a living sender). The
crank family runs the crank on the host's own churn, beside whatever the asker has reserved, and tells every peer as an event
state: each copy runs its own action 4, so its crank turns and its sound plays. A joiner mid-crank sees the milk fall in steps of ten
on the host's level (told at each crank) while its own copy's crank, whose speed is visual and per copy, stands still until the next crank `[?]`. The pour and take
family has two phases: the host reserves the churn for the asker and grants, the asker's copy replays its own body, the carton
destroyed or the butter pocketed into its own inventory, and commits what came of it; only then does the host change the
churn, and a commit with no reservation behind it is refused as a bad commit. A pour needs a carton of milk in the asker's
hand, which the host reads from the hand lane and spends at the commit. A butter that did not fit the asker's inventory is
returned, and the host keeps its butter. The butter a take makes is spawned on the asker and pocketed, never an element. The
churn's level (its milk and whether it holds butter) is the pour and take family's state kind, told at a pour, a take, each crank and the
butter edge of the host's own tick; a client's copy keeps the host's milk and butter across its own tick. A joiner gets every
churn's level at its ready edge. A reservation ends with its holder's commit or its leaving.

## Who owns what

| State | Owner | How it crosses |
|---|---|---|
| a lamp's, wall light's, spotlight's, beacon's, hot plate's or smoke alarm's switch, and the plate's heat level | the host | each change sent; a client's press is a request the host judges |
| a butter churn's milk and butter | the host | a client's crank, pour and take are asked; a take is granted to one asker, and the level is told |
| a battery charger's four slots and its plugged count | the host | a guest's put and take are asked; each is granted to one asker, whose copy replays its own action 4, and the slots are told at a put, a take and to a joiner `[V]`; every copy charges them itself `[?]` |
| the cord's power under it | the cord lane | each peer's `upd` reads its own cord's plug, which the cord lane carries |
| the food cooked on a hot plate | the host | its own food lane; the host's plate is on when any peer switched it on |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `PropActRequest` (family 14) | a client to the host | the prop's id (a tripod's, for its head) and the state the press wants: on, and the plate's heat level |
| `PropActState` (kind 3), `PropActReply` | the host to all, or a joiner or an asker alone; the host to the asker | the prop's id, whether it is on and the plate's heat level; the ask's grant or refusal |
| `PropActRequest` (families 15 and 16), `PropActCommit` | a client to the host | the churn's id and the crank, the pour or the take; the commit of a granted pour or take |
| `PropActState` (kinds 4 and 5) | the host to all, or a joiner or an asker alone | the crank event; the churn's milk (a float) and whether it holds butter |
| `PropActRequest` (family 46), `PropActCommit`; `PropActState` (kind 23) | a client to the host; the host to all, or a joiner or an asker alone | the charger's id, put or take, the slot and a put's energy, and the commit of a granted one; the four slot energies and the plugged count |

## Late join

At a joiner's ready edge the host sends every butter churn's level, and every switched prop's state (the state engine's snapshot, which
plays no transition), to that slot, apart from the prop's own birth: the hot plate's switch is in no save record, and a lamp's
record is applied at the prop lane's pace. One whose copy is not bound yet is held by element id, the newest per prop, up to 4096,
until its bind; a state past that is dropped, said and counted.

## Measured

Nothing is measured on this tree yet `[?]`. The drills: `churn_drill` (`harness/autotest/autotest_churn`) judges the
churn's crank, take, return, race, pour, empty-hand pour and far crank, and `switch_drill=smoke` the smoke detector's
legs. The switch drill (`harness/autotest/autotest_switch`, the row `switch_drill`) has the
client press seven props the host dropped, judges that the host's copy changed once and both copies read alike, has a
client far from a lamp forge a request the host must refuse as out of reach, has a rejoined client read the cast the host
switched on after the cut of its world, and has a client publish its lamp's record switched on, which must leave the
host's lamp off. The press arm also counts the clicks (one on each peer for a lamp that clicks, none for the others, red
`prop_switch_click_off`), and the join arm counts none for the joiner's states (red `prop_switch_click_in_join`) and counts the switch
states of the snapshot alone. Three more arms: `toggle` (two presses in one frame end the host on the second, red
`prop_switch_toggle_copy_base`), `level` (a forged level of 9 is kept to 4 on the plate and dropped on a lamp, red
`prop_switch_level_noclamp`) and `bindquiet` (a live state held for an unbound copy is written at the bind with no click, red
`prop_act_bind_live`).

The smoke detector: a client's own check is cancelled and counted, its silence press turns the host's alarm off on
every peer, and a forged ask to sound it is refused `[?]`.

## Known limits

The churn's take is confirmed by the taker's word: a forged "returned" keeps the host's butter while the taker pocketed one,
and a forged "poured" fills the churn without the carton's own spend being the host's to see. A reservation has no expiry: the
answer or the holder's leaving ends it. Both are retired when the host reads the taker's inventory and hand itself
(HELD-ITEM-HOST-KEY) `[?]`. The click (`lightswitch`, which the floor lamp's, the wall lights' and the spotlight's own
action plays at the prop) is played by the family for a press another player made: on the host for the press it took from a
client, on a client for a state it takes as it arrives, through `coop/props/prop_sound`. A joiner's snapshot state, a state offered
again after its copy could not take it, and every state taken while the join's reconcile window is up play none, so a joiner
hears no burst of switches it never saw pressed `[?]`. The desk lamp, the hot plate and the smoke alarm have no click of their
own, and the beacon's `open` plays its own. The salt lamp's action is a lick, not a light; the UV light,
the neon sign and the motion light have no switch of their own and follow their cord.

## Code map

| Concept | Files |
|---|---|
| the switches | `coop/props/prop_act_switch` |
| the butter churn | `coop/props/prop_act_churn` |
| the battery charger | `coop/props/prop_act_charger` |

## Custom pictures

A picture frame's, a held poster's, a held custom rug's and a flag's custom picture is the host's on every peer, by its file
name, and a client's pick of one is asked of the host.

### What the game does

With the world's custom content on, a picture frame (`prop_picture_h_C`, and `_s`, `_t`, `_v`, which inherit it), a held
poster (`prop_poster_C` and its kinds), a held custom rug (`prop_rug_c_C`) and a flag (`prop_flag_C` and its sizes) open the
gamemode's picker over the player's own custom pictures. The pick calls the piece's
`intComs_texturePickerApply(texture, index, pickedfilename)`, which sets its `filename` and paints it: a frame through `upd`,
which loads the custom picture of that name; a held poster and a flag through `setTex`; a rug through `setSkin`. Each saves
`filename` in its save record's strings. No lane carried the pick, so a client's picture was its own machine's alone.

### How it works

The name is a prop_act state family (`coop/custom_picture/custom_picture_names`: family `PictureName` 35, state kind 18, the piece's
`filename` as 0 to 60 printable ASCII bytes). The picker's apply is watched by name on the four classes. A client's pick is refused
where the apply enters, before its copy changes, and asked of the host as a family request: op 1 and the first 8 bytes of the id of
a picture the host shows (the client lists it as `mv_<16 hex>`), or op 2 to clear; a picture of the client's own folder is never
asked. The engine queues a sender's asks (8 at most, 4 a second) and judges each as for every family: the sender is not dead, the
piece is live and one of the four classes, and the sender's body is within the use trace's 2 m of the piece's bounds plus the allowance
for a lagging pose. The family then judges the request's shape and finds the host's own row of that prefix in the piece's list. The
host writes its piece's `filename` and paints it with the piece's own function, inside the asker's feedback scope, and the paint's
POST tells every client (`prop_act_state::Changed`); the host's own pick goes the same way. A refused ask is answered with the host's
name to the asker alone. A client writes the name and runs the same paint (the picture is the one its store holds for the host's row,
by the paint gate) and holds a name whose copy is not bound yet until it is; the held names keep their rows in the picture table
(`prop_act_state::ForEachHeld`). A joiner takes each name in the join snapshot after its copies exist, a copy the host births with a
name takes it at the engine's birth drain. The pieces' `filename` is declared on every peer (`coop/props/prop_record_claims`,
every-peer scope): no record writes it but its owner, and the record the host awaits from a client (a dropped piece) is kept to a
name the host announced for that piece's list. A guest lists a host picture it holds under its own `mv_<16 hex>` name, and its
record carries that name: the host reads it back to its own row of that id in the piece's list, writes and paints that name on the
piece, and the record lands with the field kept; the same answer holds for the guest's hand mirror (red `mv_name_record_off`). The
shape is MTA's: the server judges a client's change to a synced element and sends the authoritative value back when it refuses, and
element data reaches a joiner with the entity.

### The bytes [?]

The host encodes the picture of each name its pieces show and announces {list, name, SHA-256, size} (`PictureId`). A client that
does not hold that id asks for it by its hash through `coop/content_fetch` (`FileWant`; the module keeps at most four asks out over
all kinds), when the player's custom content choice lets it download. The host answers from memory with a `File` bulk stream or a
denial (`FileDeny`: the host does not give that file out, no longer keeps it, or could not send it). In one world no ask is sent twice while it has no answer; an
ask that reaches the host before the end of a delivered stream is served after it, and a repeat of a file already sent waits for a token
(eight at once, then one per 5 s). A stream that begins after downloads were switched off is refused, and the file is asked for
again when they are on. Nothing goes from a client to the host. On the client the bytes pass the hash,
the strict PNG walk, a side of 1 to 1024 and a bounded decode on the bulk worker. Bytes that fail are
refused for the connection; a transfer that breaks is asked again after 30 s and refused the third time; 256 MB is the most asked
of one host on one connection.

A picture that passed is kept on this PC under its hash (`coop/content_store`, the `content` folder of the mod's data; the row
`content.keep`, 1024 MB by default, bounds it, and Settings > Multiplayer: Custom content chooses it and deletes what is kept). A client that holds the file reads it instead of asking, for any host, with
downloads on or off, whenever the kind may show; the bytes read pass the same hash and checks, and a read moves no number of
the transfer line and nothing of the 256 MB. A kept file that is gone or damaged is asked for again. [?]

### Limits

- A player who has not said yes to the host's custom content, or whose store of 32 pictures is full of pictures pieces show,
  keeps the piece's own material [?].
- A poster on a wall (`poster_C`) and a rug laid on the floor (`rug_C`, `rug_c_C`) are building pieces: a client's picker
  on one says to take it up first, and the host's choice reaches every client in the piece's record. A file name the
  picture lane cannot carry (not printable ASCII, or too long) still crosses in the record, and the client shows the
  built-in picture [?].

### Drill

`[dev] picture_drill` (`coop/dev/picture_drill`, both peers): arms `frame`, `poster`, `rug` and `flag` (the host writes three PNGs into its own Assets folder and paints two pieces with them; the client's
director walks to the host's piece and picks the second picture's `mv_` entry as the picker does; reds `prop_act_hostrun_pre_off` on the client and
`prop_act_state_off` on the host), `ownpick` (a pick of the client's own file is refused here, the hint said and nothing asked), `cross` (a frame of each size, a held poster, a held rug and a flag each show on the client the texture its store holds for the host's announced id), `join` (the same for three pieces painted before the client joins), `deny` (the client's prompt left unanswered while the host stops keeping a picture, then answered: every ask ends; red `picture_drill_no_deny`), `policyoff` (no Want is sent and the class's default texture shows),
`hostrefresh` (the host writes picture 0's file again and imports: the client's copy shows the texture of the new id) and `clientrefresh` (the client's own importAssets lists again a held picture that no piece shows), `hostile` (the host forges the one thing `picture_forge` names: an unasked stream, a wrong id, a 2048 px IHDR, an inflate bomb, a bad filter byte, 300 rows, 40 ids; the client says PASS at the refusal it meets),
`forged` (a hand-sent ask for an announced picture on a frame 25 m away is refused for its reach and answered; red `prop_act_reach_off`), `record_client` (a record with a blank name sent to a copy the family has written does not blank it; red `fieldmask_client_keep_off`), `birth` (the host's player holds a named flag and drops it with the game's own verbs, and the client's copy of the new flag names the host's picture; reds `prop_act_born_off` and `prop_act_state_off` together) and
`record` (a client's own record with another name leaves the host's; red `picture_claim_off`). The arms `rejoin`, `cached` and `damaged` come back to a server: the client is killed once its store keeps the host's three pictures (the line `rig: MARK picture-kept`) and a new process joins (`picture_drill_life=2`); it is judged when every row is in and `content_fetch` is quiet: `rejoin` asks for nothing and holds all three, `cached` does so with downloads off and shows nothing for a fourth picture painted while it was gone, `damaged` asks once for the file whose byte was turned; reds `content_red_store_blind` (rejoin, cached) and `content_red_store_hash_off` (damaged), given to the second life only. Four client-side reds each disable one check: `picture_red_gate_off` (join), `picture_red_reappend_off` (clientrefresh), `picture_red_idcheck_off` (hostile, wrongid) and `picture_red_wantcheck_off` (hostile, begin). Each says
`rig: VERDICT picture-<arm> PASS|FAIL|INVALID` at the word that decides it. Both peers need the world's custom content rule on (the host starts with `new_game_rules=customContent=1`): INVALID at the start when it is off. The join arm ends INVALID when no copy took its name before its row. A client that leaves after its ready word ends the arm INVALID; one that left before it is a boot relaunch and the host waits for the next.

## Rugs, posters and candles: a guest lays them and takes them up

A guest lays a rug or poster roll or a candle and takes a laid one up as the host does (`coop/building/roll_act`). The guest's own call
is cancelled and the host runs the game's act on its copy.

- Take-up: the piece's own action 7 by the guest's puppet; a poster's roll goes to the guest's hand.
- Lay from the floor (rugs): the host finds the floor under the roll and turns the rug as the guest looks.
- Lay from the hand: the guest drops the roll, and once the roll has its element id asks for the lay at the preview's
  place. A press while one is under way says "Wait, the last one is still being laid."
- A candle from the hand goes the same way, laid where the guest looks, standing off the surface, with the model its right
  click chose; the host attaches it to what carries it (`coop/building/laid_candle`). Taken up, it goes to the guest's hand.
- A laid candle is lit by the host: a guest's lighter on it is asked like any other light (`coop/props/prop_act_fire_ask`),
  and every copy shows the host's burn time. A candle laid on a thing that is then moved follows it on the host alone.
- A rug roll set active with the toolgun's prop-properties tool is laid by the host, turned as that player looks.

The host checks that the player may build, that the thing is within reach, that Custom Content is on for a custom rug, that
the roll's record has arrived, that a lay from the hand names the roll this guest has just dropped and a place with
something there to carry it, and that a lay from the floor has a floor under the roll. A refusal says so in the guest's
hint feed and writes its reason to the host's log. What the host keeps per guest goes when the guest leaves; a guest's lay
under way ends with its world or its session.

The drill is `roll_drill` (`coop/dev/roll_drill.h`), arms `green`, `forged`, `record` and `candle`; its reds are the values of `roll_act_red` (`ask_off`, `yaw_host`, `reach_actor`, `surface_off`, `own_drop_off`, `mark_kept`, `swallow_off`, `wait_off`) and `mv_name_record_off`, and `candle_ask_off` for a candle lit on its copy alone.
