# Ghezra: things, tools, food and plants

One contributor's code, from the [credit ledger](../../credits.md#the-ledger); the other pages are named on [Ghezra's page](../ghezra.md).

- **A spill every peer sees** ([#74](https://github.com/VOTV-MP/Multivoid/pull/74)): a cup, a beer, a wine or a gas bottle spills through a projectile
  each peer flew on its own, so the stains landed apart or not at all. The host's decal, splash and pour now
  reach every peer (four kinds, build 267). Kept as written; two holes were closed on top: the host's copy of
  a prop another player holds -- a pose-driven hold or the mirror of the item in that player's hand -- no
  longer spills a second stain of its own, and a spill the host makes while no client is connected still
  reaches a client who joins later. The drill was moved onto the shared helpers, its joiner walks to the host
  first, and its rejoin leaves as a quit so the host's absent spill is measured.
- **One holder per prop** ([#68](https://github.com/VOTV-MP/Multivoid/pull/68)): two players who grabbed one prop both streamed it, and every other
  peer ran two drives on one copy. A peer now lets its own grab go when another hold already drives the
  prop, with the deny click and a line naming the holder, and the host keeps the first hold and refuses
  a later one (one host-to-all kind, build 271). Kept as written; the two-peer grab race that
  measures it was moved onto the shared helpers: it names its target and its go instant through the
  drill signals, takes each peer's role from the session, and judges itself, allowing the refused hold
  its one round trip before the host's refusal arrives.
- **A can's lid and contents on every copy** ([#67](https://github.com/VOTV-MP/Multivoid/pull/67)): a can opened or eaten from on one machine stayed
  shut and full on the others until the next join. A can's change now publishes its record, a client's
  through the host, and a record landing is not echoed back (no wire change). Kept as written; on top,
  the lid's flag is read through its own bit, and the drill was moved onto the shared helpers: the
  client walks to the host, every step waits on the can's state, and the host judges both peers' rows.
- **A food's one author** ([#76](https://github.com/VOTV-MP/Multivoid/pull/76)): a food's tick rolled its own temperature and spoilage on every peer and
  burnt it on each. The host is now a world food's one author and a client's copy takes its values; a
  client's bite and its let-go of a held food reach the host, and a held food stays its holder's (four
  kinds, build 272). Kept as written; on top, a client's world food is refused its tick at the script
  gate instead of parked by the tick switch (which the game turned back on), a bite and a let-go are
  judged within reach and bounded, a refused one is answered with the food's own state, the let-go is
  taken at the drop instead of polled, and the drill was moved onto the shared helpers with a
  placed-down leg. The shape follows ElvardFIC's and AquaFishhh's food lane, below.
- **One state for every plant: the host's** ([#80](https://github.com/VOTV-MP/Multivoid/pull/80)): each peer's plants grew
  on their own water, sun and rain, and the winter bushes were planted on every peer. The host now runs
  every plant and sends its state; a client's player edits go up to it. Kept as written; on top, the
  host plants only the class its own plant table names and only within the sender's reach (a client
  could make it spawn any class anywhere), the family is every class under the plant base, the
  client's own tick, sprinklers, growth areas, fire and spawners are refused at the gate instead of
  parked, the growth area's glow crosses as a cue, an edit is read before a state lands on it, and a
  ripe bush keeps its berry count. The drill moved onto the shared helpers, each arm green and red.
- **A toolgun's flags, the host's** ([#85](https://github.com/VOTV-MP/Multivoid/pull/85)): the toolgun's prop-properties tool sets a prop static,
  frozen or asleep on the pressing machine alone, so a client's freeze held only on its own screen. The PR
  made a press cross, and the host's copy and every other peer's followed (two new kinds). One of
  the request's four lanes is kept as written, the tool-flags piece; the other three (rest and settle,
  fire, the join sweep) come in their own packages and the request stays open. On top, the tool's own press
  is the seam instead of a watch on every class's init: a client's press is cancelled and goes up as a
  request, and the host judges it like the remover (the toolgun permission, a toolgun in hand, sight, and
  another peer's hold) and publishes the flags it applied, read back from the prop. A static prop reaches
  a joiner through the game's own setter, and classes that override it (a landmine, a TV) keep their own
  state. Measured first: the tool's press froze a prop from 0,0,0 to 0,1,0, and the dumps show only the
  tool and the stacker setting these flags. The drill has five arms (freeze, make-static with a rejoin,
  refused without the permission, refused out of sight, a landmine) and two reds.
- **An opened MRE's contents** ([#108](https://github.com/VOTV-MP/Multivoid/pull/108)): a client's MRE open rolled and
  spawned the contents on that client only. Now the host opens it with the MRE's own spawn, so the contents are the
  host's births on every peer. Kept as written; on top, the slot's granted verb is set and cleared with its reservation.
- **A first aid kit a client unpacks** ([#119](https://github.com/VOTV-MP/Multivoid/pull/119)): a client's unpack of a first
  aid kit ran there, so its contents stood on that client alone; now the client's unpack is
  asked of the host, which runs the kit's own spawn on its copy, so the contents are the host's
  on every peer. Kept as written. On top: the kit shares the MRE's unpack path (its
  achievements, its roll tally, the opening heard after the destroy), and the act drill's kit
  step proves every rolled content reaches the client.
- **An anchored hook a client takes back** ([#112](https://github.com/VOTV-MP/Multivoid/pull/112)): an anchored hook's
  client copy had its collision off, so a client could not take its own hook back; now the client's
  pickup is asked of the host, which takes the hook and gives the item to the one who asked. Kept as
  written. On top, the take-back has its own message kind and build, a joiner loses a hook taken
  while it loaded, and the drill proves each case.
- **A prop's nametag** ([#113](https://github.com/VOTV-MP/Multivoid/pull/113)): a nametag put on a prop showed only on the peer that clicked it; now a client's tag is asked of the host, which puts it on its copy and tells every peer. Kept as written; on top, the tag has its own message kind and build, a joiner gets the tags put on while it loaded, and the drill proves each case.
- **Containers and the hacksaw are the host's** ([#93](https://github.com/VOTV-MP/Multivoid/pull/93),
  [#94](https://github.com/VOTV-MP/Multivoid/pull/94)): a container a client broke or sawed broke only on its own screen,
  a container inside another lost its contents, a signal's photo did not travel, and a garbage container showed each
  peer its own contents. Now the host breaks it and spills its contents, the nested contents and the photo travel with
  the container, and every peer sees the host's garbage. Kept as written. On top: a client's cut is asked of the host
  before the saw finishes and runs only when granted (a refused cut shows the game's own hint), the garbage is
  announced instead of polled, a record too big is refused whole instead of cut, and drills with a red for each piece.
- **A can's state, dropped and held** ([#136](https://github.com/VOTV-MP/Multivoid/pull/136)): a can a client opened or ate from and then dropped came
  back closed and full on every other peer, and an item in another player's hand showed its default state. Now a dropped
  can keeps its lid and contents, and a held item's record goes from its holder to the host, which relays it to every
  other peer's view of that hand. Kept as written: the can's record carried at the drop and adopted by the new actor,
  the record applied to the hand's view. On top: the host judges each record (its class against the holder's hand,
  every class it names resolving, size and field bounds, finite numbers) and paces it, a joiner gets every held item's
  record, the record is read when the game changes the hold rather than polled, and a drill with a red for each
  mechanism.

- **A glowstick that stays stuck** ([#162](https://github.com/VOTV-MP/Multivoid/pull/162)): a glowstick a client stuck to a wall, the floor or a prop hung
  free on every other screen, and the host's copy, the one the save keeps, never stuck. Now the stick goes to the host,
  which sticks its own copy where the client struck and every peer shows it. Kept as written: the stick sent as the
  glowstick's record, the host's copy stuck from it. On top: the host judges each stick (the player's own last hold,
  its reach, a surface under a stick to the world, the struck prop's frame for a stick to a prop) and answers a refused
  one with its own record so the client's copy comes free; a stick to a prop follows the prop; a stuck glowstick taken
  again is freed on the host first; a joiner gets every stick, including one made while it loads; and a drill with a
  red for each mechanism.

- **The crowbar a pry hands back** ([#161](https://github.com/VOTV-MP/Multivoid/pull/161)): a client's pry destroyed the
  crowbar in its hand and spawned a new one on its own game only, so the crowbar was gone for every other player. Now that
  birth is a player's own and crosses to the host like a drop. Kept as written; on top, the pry and the toolgun are asked
  by name again after a world reload, and the probe became a drill with a red (an open pry, a pry given up, a rejoin and a
  host reload). The plank a pry frees and a pry's host grant are packages of their own.
- **A prop a player walks into** ([#99](https://github.com/VOTV-MP/Multivoid/pull/99)): a prop a player walked into moved on that player's screen only, and
  the two copies came to rest apart. Now the player who bumps a resting prop syncs it, as a request the host checks,
  and every other copy follows that player's stream to the same rest. Kept as written: the claim of a body push and its
  watch around a player. On top: the host's own push flown by the host, a push's end left asleep at its pose only once
  the body sleeps, the watch reading only the player's own body, and a drill with a red for each mechanism.

- **An extinguisher's foam on every peer** ([#134](https://github.com/VOTV-MP/Multivoid/pull/134)): a spray from the hand and a runaway's
  thrust showed only on the machine that ran them. Now every peer shows each player's spray on its copy of that hand and the
  thrust on its copy of the extinguisher, a joiner is told both, and the charge is the host's count. Kept as written: the spray
  told to the host and every peer, the host's count of the charge. On top: every peer casts the game's ray from its copy of the
  sprayer's hand, so each player's own fire still goes out; a client's damage to its copy asks the host, which judges it and
  sets its own copy off; a hand change ends a spray at once; and drills with a red for each half.
- **A held prop that stays in the hand** ([#174](https://github.com/VOTV-MP/Multivoid/pull/174)): the item a player held, shown on the other screens, sank through the
  floor or hung in the air once its record was written into it, because the prop's own load turns its physics back on. Kept as
  written: the display made again after the record's write. On top: one definition of a display the hand's spawn and the kerfur's
  disc carry use too, and a drill arm with a red.
- **The base's grime across a rehost** ([#179](https://github.com/VOTV-MP/Multivoid/pull/179)): a save replay that ran while a session
  was live read the map's own decal deletes as wipes and lowered the save's grime (935 decals on the rig). Kept as written: the
  replay is watched and the lane forgets as it begins. On top: a drill that judges only a cycle whose replay the session saw, with a red.
- **Fallen leaves and a cleaned stain** ([#188](https://github.com/VOTV-MP/Multivoid/pull/188)): autumn leaves grew on each machine apart,
  and a stain cleaned away stood on the others. Kept as written: the host's leaves go out as spills, a decal's end as its own mark.
  On top: a peer's grime value is bounded, leaves have their own join record and are indexed as they spawn, a joiner holds the
  host's leaves, and drills with a red for each.
- **A dingus found by anyone is quiet for everyone** ([#181](https://github.com/VOTV-MP/Multivoid/pull/181)): a dingus found by one player kept playing its music on the
  other screens, and a found one carried and dropped played again. Kept as written: his two commits, renumbered to this tree's
  build. On top: the find is caught as the game makes it instead of scanned twice a second; a client's report is judged by the host
  (its reach, a budget, a live dingus) and told to everyone; a copy born later, or loaded found from a save, is marked as it appears;
  drills with reds, and a hostile arm that forges reports.
- **Every gas can pours** ([#195](https://github.com/VOTV-MP/Multivoid/pull/195)): the host took a client's
  pour only from the plain can in the hand. Kept as written: a subclass in the hand, or a can carried by the grab, pours, into the
  woodchipper, the ATV and the generator (the generator's carried-can leg is in his probe). On top:
  the three judges ask one check for a can in the hand or carried, by a cached pointer, a carried can bounded by the host's own
  copy of it, and drills pour from a mini can and a carried big can, each with a red.
- **A prop on its side stops streaming** ([#186](https://github.com/VOTV-MP/Multivoid/pull/186), its turn-measure commit): a still prop lying at pitch -90 reads back a new
  yaw and roll of the same sum on every read, so the per-axis check never saw it stop and its stream ran for minutes. Kept as
  written: a turn is the angle between the two quaternions, in the drive's send check and the body push. On top: a boot selftest
  of the measure, and the rest compare's own copy of the angle folded into it. The rest of #186 waits for its own proof.

- **A bucket's water and concrete** ([#187](https://github.com/VOTV-MP/Multivoid/pull/187), [#194](https://github.com/VOTV-MP/Multivoid/pull/194)): a bucket's water, soap and alcohol and a concrete bucket's
  concrete ran only on the peer that changed them, and the base's mop bucket matched none of the bucket rules.
  Kept as written: his three commits, renumbered to this tree's build. On top: the host's rows carry a numbered row to every
  copy and all of them to a joiner, and each copy is held to the host's row as it ticks; a client's soap, dip, mix, trowel and bag
  transfer are asked of the host through the prop actions' request and judged by the game's own rules, the held bag counted by
  the host; a dropped bucket's record is checked against the class's bounds; drills with reds, and a hostile arm that forges the asks.

- **A held item's subclass counts as the item** ([#202](https://github.com/VOTV-MP/Multivoid/pull/202)): the host judged a client's held item by its exact class name, so the rapid RPG
  (an RPG with nothing of its own) had its shot refused as "no launcher", and duct tape (a toolbox with nothing of its own) was refused at the
  ATV repair. Kept as written: the held class's parent chain is walked by the judges, the grenades and the other spends staying exact.
  On top: drills fire the rapid RPG and repair the ATV with duct tape, each with a red. The same refusal was found in the grime judge's
  wall fixer by request #201, and that fix is `9482fd13b`.
- **A raw patty, sausage or dough converts on the host** ([#209](https://github.com/VOTV-MP/Multivoid/pull/209)): these foods act through their own action 4, which makes another food and
  destroys the one pressed, so the prop act lane never saw it and a client converted its own copy. Kept as written: each has its own
  row, the client asks and removes its copy only on the grant, and the host runs the conversion, so the new food is the host's spawn on every
  peer; renumbered from kConvert 8 to 9 to this tree's kFamily. On top: a conversion that did not end the host's copy is counted, the
  convertible classes are counted once, the lane's pure decisions have their own file, a joiner is sent the converted food and never the
  raw one, and a drill converts each raw food with reds, one of them for the joiner.
- **A client's crop harvest is the host's, and so is its yield** ([#115](https://github.com/VOTV-MP/Multivoid/pull/115)): a client's
  harvest of a ripe crop ran on its own copy, so its yield stayed on its screen alone, and a white mushroom was held off the wire, so
  a client never saw one. Kept as written: a client sends its harvest of a ripe crop to the host as a plant edit, which the host
  checks and runs as the plant's own harvest, and the white mushroom crosses as any prop, only the host's turning into a puffball;
  his harvest drill. On top: the harvest bit moves the build, a harvest of a plant the host does not hold is refused,
  never read as a planting, and answered with that plant's end, a client clears a white mushroom's timer at its own BeginPlay
  instead of a poll, and the drills decide on events, each with a red.
- **The mushrooms measured** ([#107](https://github.com/VOTV-MP/Multivoid/pull/107)): his drill reads the mushroom spawner, a
  client's pickup, the growing stage, the puffball and the spore's planting on both peers. Kept as written, with the hit result's
  optional physical material. On top: it ends on the family verdict, with two reds that drop the spawner's and the spore's rows.
- **A client's scoop of a trash pile is the host's** ([#248](https://github.com/VOTV-MP/Multivoid/pull/248)): a client's shovel or rake
  scoop of a trash pile ran on its own copy, so the pile and what it gave stayed on that screen alone. Kept as written: the client
  asks the host, and the scoop is run there. On top: the host's judge rides the intent queue and checks the tool, that the pile is
  still there and that the player is in reach, the dig sound goes to the asker, and the pile drill forges asks, each with a red.
- **A laid garden hose on every peer** ([#91](https://github.com/VOTV-MP/Multivoid/pull/91)), brought over from Watchers of the
  Void (ElvardFIC, MIT; see `THIRD-PARTY-NOTICES.md`): a hose laid from a faucet to a sprinkler stood on its layer's copy alone.
  Kept as written: the hose crosses as its own save record, tied to its faucet and sprinkler by key, and a client's lay, change
  or take-up goes to the host; renumbered from kinds 240/241 to 312/313 and from build 279 to this tree's build. On top: the
  lane takes the game's own finish, cut and pickup events instead of a poll; the host builds a client's hose from checked
  points and ends (reach, the faucet's connector, the step, the sprinkler at the end, a length cap), with a budget and live
  caps, and answers every refusal with its own hose; a joiner is sent the host's hoses and the removals since its save was
  cut; and a drill lays, runs, cuts, forges and rejoins, each with a red.
- **A metal detector on every peer** ([#292](https://github.com/VOTV-MP/Multivoid/pull/292), its detector half): a detector's check, its beep and its pulse showed on
  its holder's screen alone. Kept as written: the check crosses as its own message (renumbered to kind 356 and this
  tree's build), and every player sees and hears every detector. On top: the check is read from the game's own
  checkRadius after it runs, not a poll; the host bounds a client's found check by its reach and a rate budget and
  passes the rest on; a remote holder's beep is one kept sound restarted as the game's is; and a drill sends a near
  and a forged far check, each with a red. The PR's dig, hole and spawner half waits for its own lane.
- **A search made anew for each pushed prop** ([#480](https://github.com/VOTV-MP/Multivoid/pull/480)): a prop that moved beside a player asked whether an
  ATV carries it, and each question walked every class in the game, over a millisecond on the client. Kept: the finding and its timer. Done
  otherwise: the classes are remembered in the ATV search itself, so every caller has it, and the watch keeps no list of its own.
- **A client's vacuum takes in what it pulls** ([#479](https://github.com/VOTV-MP/Multivoid/pull/479)): the pull is the client's own hold on the
  thing, and the host refused the take because its copy stood still under that very hold. The request found that and let a client's
  hold count as moving it. Kept: that. Done otherwise: only the hold of the player who asks counts, as a second player could
  otherwise take what the first one pulls; and its drill now has two guests, and a host alone.
- **A blast for everyone** ([#528](https://github.com/VOTV-MP/Multivoid/pull/528)): a gas can or bomb barrel a guest broke was gone without a blast. Kept: its lethal hit goes the way of a
  container's, and the host's copy blasts. Added: one thrown far from the guest blasts too.
- **A spawner's one TV** ([#530](https://github.com/VOTV-MP/Multivoid/pull/530)): a guest's copy of the TV spawner rolled a TV of its own beside the host's. Kept as written, with its drill.
- **Paper from a torn sheet** ([#531](https://github.com/VOTV-MP/Multivoid/pull/531)): what a guest's pencil made of a sheet stood on that machine alone. Kept as written, with its drill.
- **A nailed prop stays** ([#540](https://github.com/VOTV-MP/Multivoid/pull/540)): a guest could carry or push what is nailed down. Kept: the host asks the nails. Added: a guest's swing
  does not move it either, and the host's own hand still takes it, as in the single game.
- **Cups and jars** ([#464](https://github.com/VOTV-MP/Multivoid/pull/464)): a drunk coffee's cup and a jar washed at the second water stayed on one machine. Kept as written.
- **Mining** ([#465](https://github.com/VOTV-MP/Multivoid/pull/465)): a guest's ore was theirs alone, and the host never counted the hit; a crystal and a vein rolled differently for everyone. Kept.
- **A full floppy box** ([#477](https://github.com/VOTV-MP/Multivoid/pull/477)): a box taken out of the inventory with discs in it looked empty to the others. Kept as written, with its drill.
- **The secret wall** ([#457](https://github.com/VOTV-MP/Multivoid/pull/457)): a guest's swing never broke it. Kept: the host runs the hit. Added: a radiator or TV a guest hits moves for everyone.
- **Every open container** ([#484](https://github.com/VOTV-MP/Multivoid/pull/484)): bowls, plates, baskets and shelves held other things on each machine. Kept: the host's contents for all of them.
  Added: the buckets, and the place of each thing in its container.
- **A metal detector across the map** ([#526](https://github.com/VOTV-MP/Multivoid/pull/526)): another player's beep had no falloff. Kept as written, with its drill: it ends at 20 m.
- **Tools in use** ([#509](https://github.com/VOTV-MP/Multivoid/pull/509)): the others heard no welder, saw or gravity gun. Kept: which sounds go out, looked up without case. Done otherwise:
  one table for all the players' sounds, the small ones heard only near, and the same table on every machine whatever the spelling.
- **A mined vein and a safe's dial** ([#511](https://github.com/VOTV-MP/Multivoid/pull/511)): only the player at them heard them. Kept: the nine sounds, placed at the thing. Done
  otherwise: the one table, and the dial is heard only near.
- **A long page in the hand** ([#532](https://github.com/VOTV-MP/Multivoid/pull/532)): the others saw a blank paper. Kept as written: the longer bound. Added: its drill reads the page's length.
- **The kavotia and Igetis guns' beam** ([#405](https://github.com/VOTV-MP/Multivoid/pull/405)): no player saw it, not even the shooter. Kept: the beam on the shooter's gun and on every
  watcher's copy of it. Added: the beam's asset is looked up again when a new world has let it go.
- **The RPG's rocket and aim laser** ([#570](https://github.com/VOTV-MP/Multivoid/pull/570)): the others saw neither the guided turns nor the laser. Kept: both, the host's checks and the
  joiner's view of a rocket in flight, six commits in one. Added: a rocket whose end got lost leaves the others' screens after five seconds.
- **A sponge dip** ([#507](https://github.com/VOTV-MP/Multivoid/pull/507)): one dip lowered the bucket, raised it and lowered it again on a guest.
  Kept as written.
- **A bucket's water** ([#284](https://github.com/VOTV-MP/Multivoid/pull/284)): a guest's fill, pour and dip stayed on one machine; Kit1112 ported it
  to the newer main (#517). Kept: the host decides. Changed: one request carries the level both ways.
- **The pressure washer** ([#276](https://github.com/VOTV-MP/Multivoid/pull/276)): a guest's spray was refused as no tool. Kept. Changed: the reach
  follows how far the drops fly.
- **A soap bar** ([#270](https://github.com/VOTV-MP/Multivoid/pull/270)): its uses were counted apart on each machine. Kept: the idea; the code is
  rebuilt on the prop verbs.
- **A guest's walls and nails** ([#519](https://github.com/VOTV-MP/Multivoid/pull/519)): the game refused a guest's building tools, and a
  pin's nail was theirs alone. Kept: the host places the piece by the tool in their hand. Added: only the sides and turns the tool can make, and
  a nail that strikes nothing goes back to the pocket.
- **Candles** ([#529](https://github.com/VOTV-MP/Multivoid/pull/529)): a guest laid, lit and took them up on one screen. Kept. Added: a candle whose
  support goes leaves no second one on a guest.
- **A snowman** ([#541](https://github.com/VOTV-MP/Multivoid/pull/541)): each player built their own. Kept: one for everybody, with its decorations.
  Added: a snowball grows no faster than the game lets it, and a refused blow leaves the snowman standing.
- **An arir crate's sparks** ([#533](https://github.com/VOTV-MP/Multivoid/pull/533)): only the one who pressed it saw them. Kept. Changed: they play
  once for that player too.
- **Wires** ([#571](https://github.com/VOTV-MP/Multivoid/pull/571)): a drawn or cut wire stayed on one screen. Kept: the wire is the host's,
  and a joiner is told every wire. Added: a guest draws with the wire tool in hand, each end lies on what it is tied to, and a wire drawn
  from a cut one keeps its hold.
- **An oil lamp and a TV remote** ([#371](https://github.com/VOTV-MP/Multivoid/pull/371)): a guest's lamp lit on one screen, and the remote
  was refused from afar. Kept. Changed: a remote reaches only the lamp it is linked to; the blinking lamp is left alone.
- **A party demon** ([#373](https://github.com/VOTV-MP/Multivoid/pull/373)): a guest's hit lit nothing. Kept. Added: only the player's own
  hit is asked of the host.
- **A thrown blade** ([#416](https://github.com/VOTV-MP/Multivoid/pull/416)): it stuck on one screen and flew on or fell on the others.
  Kept: the stick is the host's. Added: a throw that lands early still sticks, a joiner waits for what was struck, and a blade comes loose
  with it.
- **A garbage gun** ([#307](https://github.com/VOTV-MP/Multivoid/pull/307)): a guest's clump stayed on its own screen. Kept: the host makes
  it. Changed: the guest's own clump is never made, and the host looks for the gun in that hand.
- **Held tools** ([#294](https://github.com/VOTV-MP/Multivoid/pull/294), [#308](https://github.com/VOTV-MP/Multivoid/pull/308),
  [#296](https://github.com/VOTV-MP/Multivoid/pull/296)): a flamethrower's flame, a crank flashlight's flash and an arir gun's opening and
  shots showed to their holder alone. Kept: every player sees them. Changed: the three share one path; a copy lights without the crank's
  name tag; the arir beam's hits run on the host, a thrown gun's too.
