# Ghezra

One contributor's code, from the [credit ledger](../credits.md#the-ledger).

- **A beam with a hole in it** ([#71](https://github.com/VOTV-MP/Multivoid/pull/71)): a remote player's flashlight cone starts inside its head, and the game
  turns shadow casting off on a real player's two body meshes but a puppet kept the class default, so its body
  cut a flickering silhouette out of its own beam on every other screen. The puppet's spawn now switches both off
  through the engine's setter. The commits are kept as written; the beam drill logs the flags, `CastShadow=1` on
  both meshes without the fix and `0` with it.
- **A battery that ran out for one peer only** ([#79](https://github.com/VOTV-MP/Multivoid/pull/79)): at empty the game's tick clears the flashlight bool and
  hides the light without calling a function, so nothing went out and the others' puppet stayed lit. The sender
  now compares the bool with what it last sent. Kept as written; the drill was made to read only its own run's
  signals and to wait on the game instead of fixed delays (the second of two runs in one folder had judged the
  first run's signals), and it fails both directions without the fix.
- **A header for the linker** ([#66](https://github.com/VOTV-MP/Multivoid/pull/66)): `SteamNetworkingIPAddr::ToString`'s inline body lives in
  `isteamnetworkingutils.h`, which `session_receive.cpp` now includes instead of relying on another file to.
- **The desk's signal view** ([#81](https://github.com/VOTV-MP/Multivoid/pull/81)): the two bounds of `remapValue` and `visualizerMode` were polled by
  nobody, so each stayed on the machine that set it and a joiner got none. They now ride the desk input
  lane and the joiner's desk state (build 265), applied through the game's `updRemap` and `setCanvas`.
  Kept as written; its drill was moved onto a shared peer-signal helper that reads only its own run, and its
  joiner now waits for the host's state before reading it (a read one second early had looked like a miss).
- **A dish's slew, heard whole** ([#82](https://github.com/VOTV-MP/Multivoid/pull/82)): a client's dish is a parked copy moved by the host's poses, so it
  played one motor sound where the host's body plays a hum, the motor, a clunk per axis and a fading end. The
  client now plays that sequence from the edges in the stream it already applies. Kept as written; the hum now
  starts on the stream's moving flag, as the host's starts at the slew's order before its random wait, and the
  drill judges the client's sequence against the host's itself.
- **A save every player hears of** ([#69](https://github.com/VOTV-MP/Multivoid/pull/69)): a client's world save is blocked, so the game's SAVED indicator
  showed on the host alone. The host now hears its own world write and the game's refusal during an event,
  and every player gets one chat line per attempt (a new host-only kind, build 266). Kept as written; its
  drill now counts the notices and judges the client's against the host's and against its own steps.
- **A spill every peer sees** ([#74](https://github.com/VOTV-MP/Multivoid/pull/74)): a cup, a beer, a wine or a gas bottle spills through a projectile
  each peer flew on its own, so the stains landed apart or not at all. The host's decal, splash and pour now
  reach every peer (four kinds, build 267). Kept as written; two holes were closed on top: the host's copy of
  a prop another player holds -- a pose-driven hold or the mirror of the item in that player's hand -- no
  longer spills a second stain of its own, and a spill the host makes while no client is connected still
  reaches a client who joins later. The drill was moved onto the shared helpers, its joiner walks to the host
  first, and its rejoin leaves as a quit so the host's absent spill is measured.
- **A vent crawl every peer sees** ([#78](https://github.com/VOTV-MP/Multivoid/pull/78)): the crawler's crawl, doors and keypads already crossed,
  but what its own graph plays -- the vent steps, the crawl's steps, the metal break and burst, the
  signal room door's power and the vent's swing -- played on the host alone. The host now cues each
  peer when its box is entered, and every client plays the sequence itself. Kept as written; on top,
  a joiner is told where a crawl stands (one host-only kind, build 269) and finds the vent at the
  host's own end pose, the host's record of the crawl outlives its last client leaving, and the
  three times cite the blueprint's own delays. The drill was moved onto the shared helpers, walks
  into the box instead of teleporting, and rejoins after the crawl.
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
- **One set of ambient creatures** ([#83](https://github.com/VOTV-MP/Multivoid/pull/83)): each peer's spawners rolled their own deer, walking
  trees, hexahive and sus holes, and beehive branches. A client's spawners lose their tick and its
  beehive timer is paused; the host's deer and trees are mirrored by the npc lane, a tree's size and
  landing cross as one kind, and holes and branches cross by place as another (two kinds, build 273).
  Kept as written, except the host-side sus-hole roll around each client, which was not adopted; on
  top, a client's spawners are refused at the script gate, a sus hole is its player's roll made by the
  host, a branch is bound by its nest's birth key and the join ends the census, the ambient actors end
  at their end of play, a deer's mirror keeps its tick on a refreshed floor, and the drills were moved
  onto the shared helpers with a host verdict.
- **A woodchipper every peer runs the same** ([#88](https://github.com/VOTV-MP/Multivoid/pull/88)): a chipper's fuel and its on/off lived on
  whichever machine touched it, so the host's chipper, the one that eats the props, could stand off and
  empty while a client poured and pressed its own copy. The host's fuel and switch now reach every peer,
  and a client's pour and press go up as requests (two kinds, build 279). Kept as written; on top, a
  client's copy runs no tick and no intake (refused at the script gate), so only the host burns fuel,
  eats a prop and drops a clump. The host's state is sent from the game's own checkActive and button
  instead of polled, and the client's pour and press are read from the game's functions instead of a fuel
  threshold. The host judges each request (reach, rate, a living sender, the gas can in its hand, room in
  the tank, the state wanted) and answers a refusal to the sender alone. A joiner is told which chippers are
  on, and the drill was moved onto the shared helpers with a host verdict. A client cannot yet feed a prop
  to it: measured, the host's chipper did not eat a dropped paper, so that is a tracker line.
- **One state for every plant: the host's** ([#80](https://github.com/VOTV-MP/Multivoid/pull/80)): each peer's plants grew
  on their own water, sun and rain, and the winter bushes were planted on every peer. The host now runs
  every plant and sends its state; a client's player edits go up to it. Kept as written; on top, the
  host plants only the class its own plant table names and only within the sender's reach (a client
  could make it spawn any class anywhere), the family is every class under the plant base, the
  client's own tick, sprinklers, growth areas, fire and spawners are refused at the gate instead of
  parked, the growth area's glow crosses as a cue, an edit is read before a state lands on it, and a
  ripe bush keeps its berry count. The drill moved onto the shared helpers, each arm green and red.
- **A disc full of server data, and a module row bought by the host** ([#86](https://github.com/VOTV-MP/Multivoid/pull/86)): a disc of about 21
  dish rows passed the slot lane's 32 KB ceiling and the save record's, so the box stopped syncing and an
  eject left the host a blank disc; and a client's press on a module row of the upgrade panel paid on its
  own machine alone, until the host's next balance put it back. Both ceilings were raised to one blob, and
  the press became an intent the host runs on its own row (build 282). Two of the PR's three commits are
  kept as written; on top, one ceiling for a disc record, defined once and used by the sender and the
  receive (56,092 B), with a record over it refused at the receive and its size logged. A full box disc at
  32 writes measured 48,982 B and a laptop disc at 31 writes 47,460 B, both under it. The host presses
  a module row only for the laptop's holder and at a rate limit, a refused press is answered to the sender alone with the host's
  balance and levels, and the storeless rows charge their price, as row 23's 30 credits measured. The two drills were
  moved onto the shared helpers, wait on the peers' state, are judged on the host, and have a join arm and
  a red each. The third commit (two discs put in one slot end as a swap) waits: the loss it answers comes
  from the disc slots being read once a second while the game announces both acts, and a swap on top of
  that poll would extend it. The slots move onto the game's insert and eject events first, then the swap
  is re-judged and the request stays open until then. A zip disc (1024 writes) still exceeds the ceiling
  and is refused with its size logged; carrying it needs chunked records, a tracker line.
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
- **Room for more message kinds** ([#117](https://github.com/VOTV-MP/Multivoid/pull/117)): the reliable lane named a message's kind in one byte, and
  its 256 values were nearly spent. The kind now takes two bytes in the header's first pad byte, so the header
  stays eight bytes and every existing kind is the same bytes on the wire. Kept as written; on top, every
  per-kind table and check covers the new space, a kind past it is said once instead of vanishing, and the
  CI drill and the kind gate read the wider enum.
- **An opened MRE's contents** ([#108](https://github.com/VOTV-MP/Multivoid/pull/108)): a client's MRE open rolled and
  spawned the contents on that client only. Now the host opens it with the MRE's own spawn, so the contents are the
  host's births on every peer. Kept as written; on top, the slot's granted verb is set and cleared with its reservation.
- **A zip disk dropped in the drone sack** ([#111](https://github.com/VOTV-MP/Multivoid/pull/111)): a client's
  disk dropped into the drone sack was filed on that client only, and the sack's call destroyed the prop,
  taking the host's copy with it unsold. Now the client's put from the sack is cancelled and the host, which
  runs the same overlap, files it. Kept as written; on top, the cancel lists none of its callers: on a
  client every overlap put into a shared container is cancelled, the roomba's own pickup the one named
  exception, and the drone sack drill's arm 2 carries its prop over the sack and says its verdict.
- **One walking mannequin, the host's** ([#84](https://github.com/VOTV-MP/Multivoid/pull/84)): each peer's mannequin spawner rolled its own walkers and
  each copy ran its own brain, so a client's walker drifted from the host's and hunted whoever it liked. The PR froze the
  host's walker on a client's view and steered it toward the nearest player (two kinds). Kept for its authorship and for
  the hit it delivers: a walker's hit lands on the client it strikes, a ragdolled puppet is spared, and the host's copy of
  the hit sound is held back. On top, a client refuses the mannequin spawner at the script gate and its copy runs only its
  begin-play and its destroy, with a nav pawn that takes no controller; the host's walker moves its copy on the drive
  stream, claimed at its network id; a walker hunts one player and keeps it until that player leaves, dies or leaves its
  range; it freezes on its target's gaze only, the host answering the walker's own gaze reads with that client's level;
  its pose and target cross on their edges and to a joiner (two kinds, build 283); and the drills became one drill on the
  shared helpers with a host verdict, seven steps and a red arm for each mechanism.
- **One timer clear for six callers** ([#105](https://github.com/VOTV-MP/Multivoid/pull/105)): six hand-built copies of the engine's timer clear became one helper. Kept as
  written; on top, the helper resolves the engine's function on every call until it
  is found, so no caller can read another caller's failed attempt as its own.
- **A drill keeps its players fed and rested** ([#100](https://github.com/VOTV-MP/Multivoid/pull/100)): a long drill's players fainted from hunger and sleep before it ended. Kept as
  the idea; on top, it became a dev switch of the existing vitals keepalive, so each
  player refills its own food and sleep through the game's vitals, with no second
  helper beside it.
- **A joiner's empty equipment slots** ([#114](https://github.com/VOTV-MP/Multivoid/pull/114)): a joiner's empty equipment slots were written as zeroed structs the game never
  reads as free, so a player could wear nothing new. Kept as written; on top, the
  blank is read from the save object's own defaults rather than typed, and the drill
  fails only on the game's own "Not enough space" answer.
- **A knocked-down pinger frees the desk** ([#97](https://github.com/VOTV-MP/Multivoid/pull/97)): a pinger knocked down or killed at the desk kept holding it. Kept as written; on
  top, a death frees it too, through a life edge that now also fires for a player
  already dead when their copy first appears, once that player's world is ready, and
  the drill decides each arm at the host's reconcile rather than on a timer.
- **An ATV's fuel, modules, controls and horn** ([#89](https://github.com/VOTV-MP/Multivoid/pull/89)): a client's refuel,
  repair, module fit or take-off, its lights, brake and turbo, and its horn changed that
  client's copy of the ATV only, and each peer burnt its own fuel. Now a client's act is
  asked of the host, which judges it, applies it and publishes the result to every peer;
  the driver's controls and horn ride its stream, and the host takes the driver's burn only
  from a block that has seen the host's latest state. Kept as written: the host as the ATV's
  one author, the module refund of a refused fit. On top: every request is answered, a client
  holds the ATV's state until its answer comes, a request from a player still loading waits
  until they are ready, the horn is a level in the stream, and a drill with a red arm for
  each mechanism.
- **A first aid kit a client unpacks** ([#119](https://github.com/VOTV-MP/Multivoid/pull/119)): a client's unpack of a first
  aid kit ran there, so its contents stood on that client alone; now the client's unpack is
  asked of the host, which runs the kit's own spawn on its copy, so the contents are the host's
  on every peer. Kept as written. On top: the kit shares the MRE's unpack path (its
  achievements, its roll tally, the opening heard after the destroy), and the act drill's kit
  step proves every rolled content reaches the client.
- **A client's hovering drone** ([#96](https://github.com/VOTV-MP/Multivoid/pull/96)): a client's copy of the delivery drone ran its
  own physics between the host's poses, so a hovering drone shook and drifted; now the copy
  leaves the physics simulation and plays the host's poses back on the host's clock. Kept as
  written: the pose stamped with its send time, the playback delay. On top: each drone frozen
  on its own, the freeze given back if the engine refuses it, and a drill whose red puts the
  copy back into physics and fails on its drift from the hover.
- **Leaving from the pause menu during an event** ([#124](https://github.com/VOTV-MP/Multivoid/pull/124)): the pause menu would not let a player
  leave while a world event ran; now its leave runs, with the event's gate answering only the
  menu's own call, and the video camera's viewfinder hint follows the camera in hand. Kept as
  written. On top: the leave watch binds its classes once, and drills with a red for each.
- **The base computer's short circuit** ([#95](https://github.com/VOTV-MP/Multivoid/pull/95)): a liquid spilled on the base computer
  shorted it on one peer alone; now the short circuit is the host's on every peer, and a
  joiner sees a desk that is already shorted. Kept as written: the host's flag and its
  publication. On top: the game's own call is watched instead of a poll, a client's short is
  asked of the host and judged (alive, in reach, within a budget) before any desk sparks, and
  a drill that walks to the desk with a red for each side and the join.
- **The sky teleport's, a faucet's and the alien sounds** ([#104](https://github.com/VOTV-MP/Multivoid/pull/104)): the earth teleport's sky sounds, a
  faucet's click and the alien noises played on one peer alone; now each crosses to every
  peer, and a joiner hears the alien noises that are still out. Kept as written: the sounds
  matched by the game's own sound assets, the faucet click on its flip. On top: the assets
  found once per world, the alien replay counted per event, and a drill with a red for each
  sound and the join. Its harvest half waits for the harvest lane.
- **A client's own nightmare** ([#125](https://github.com/VOTV-MP/Multivoid/pull/125)): a nightmare was the host's alone; now a
  client sleeping in a bed rolls its own nightmare, once per rest, from the bed's own odds, and
  its puppet hides on the other peers while it dreams. Kept as written: the game's own wakeup
  and dream calls. On top: the roll and the hide ride the sleep lane's events, and a drill
  with a red for the roll and the hide.
- **The cargo lift** ([#118](https://github.com/VOTV-MP/Multivoid/pull/118)): the cargo lift moved on each peer alone,
  so a client could ride a lift the host never moved; now the lift is the host's, on every
  peer, and a client's press is asked of the host. Kept as written: the host as the lift's one
  author. On top: a refused press answered, a client's copy that never reverses on its own, the
  kinds renumbered onto the two-byte range, and a drill with a red.
- **An anchored hook a client takes back** ([#112](https://github.com/VOTV-MP/Multivoid/pull/112)): an anchored hook's
  client copy had its collision off, so a client could not take its own hook back; now the client's
  pickup is asked of the host, which takes the hook and gives the item to the one who asked. Kept as
  written. On top, the take-back has its own message kind and build, a joiner loses a hook taken
  while it loaded, and the drill proves each case.
- **A prop's nametag** ([#113](https://github.com/VOTV-MP/Multivoid/pull/113)): a nametag put on a prop showed only on the peer that clicked it; now a client's tag is asked of the host, which puts it on its copy and tells every peer. Kept as written; on top, the tag has its own message kind and build, a joiner gets the tags put on while it loaded, and the drill proves each case.
- **A fuse or an upgrade a client installs from its hand** ([#110](https://github.com/VOTV-MP/Multivoid/pull/110)): a client's fuse insert or generator upgrade from its hand was refused and rolled back above the easiest difficulties, because the host only took an install against a spend it saw in the world; now the host takes it against the hand the client holds.
  Kept as written; on top, the two time windows became the hand lane's own facts (the last held item and one use per hold, judged as the request arrives, the judge the ATV already used), an item pays for one install only, and the drills prove a forged and a doubled install refused.
- **The refiner's cap label** ([#106](https://github.com/VOTV-MP/Multivoid/pull/106)): the refiner's cap label (the cap button's tag and the screen's
  level) showed a different level on each peer; now every peer repaints its own label from the
  synced cap level and module, a joiner included. Kept as written: the repaint at the cap press
  and the module plug. On top: an owed repaint runs at the desk's own BeginPlay instead of a poll,
  the label is repainted once when the lane starts, and a drill with a red for the repaint.
- **A backrooms trip is one player's** ([#126](https://github.com/VOTV-MP/Multivoid/pull/126)): a clip through the walls sent the whole
  session to the backrooms; now the trip is the clipping player's alone: the map loads below the
  running world for that player, the others keep playing, and the host can close the backrooms
  for everyone. Kept as written: the map loaded below the world, the host's switch, the visit
  keeping its controller, view and dropped item, the dark sky. On top: the visitor's copy hidden
  by its own pose (a joiner included), one owner for a copy's hidden flag, the host's switch held
  at the game's own clip check, the visit's exit guards for the whole visit, and a drill with a
  red for each mechanism.
- **The black orb is the host's** ([#127](https://github.com/VOTV-MP/Multivoid/pull/127)): the orb, its encounters and its laps ran on each peer apart, so a
  client met it only after a rejoin; now the host runs it and every peer, a joiner included, shows the host's.
  Kept as written. On top: the orb keeps its laps instead of looking them up again, a catch it cannot revive
  is spared, and a drill that moves no player, with a red for the encounter's start.
- **The ambient UFOs are the host's** ([#128](https://github.com/VOTV-MP/Multivoid/pull/128)): the UFOs crossing the sky were each peer's own; now the host's
  fly on every screen. Kept as written. On top: a UFO's path follows its spawn instead of a rescan, a joiner
  meets the UFOs a leave had drained, and a drill with a join arm and a red.
- **The earth teleport's sky** ([#129](https://github.com/VOTV-MP/Multivoid/pull/129)): the teleport turned the sky only for the player who used it; now
  every player's sky turns. Kept as written; on top, a drill with a join arm and a red.
- **The robot cleaner is the host's** ([#130](https://github.com/VOTV-MP/Multivoid/pull/130)): the cleaner ran on each peer apart; now the host's runs on
  every peer and a client's switch press is asked of the host. Kept as written. On top: the switch is watched
  instead of polled, a press made before the host's copy exists is held, the overlap check does not exempt
  the cleaner, and a drill with a join arm and two reds.
- **A selftest every tick** ([#163](https://github.com/VOTV-MP/Multivoid/pull/163)): the life-edge selftest's caller is the install pump, which runs every tick, so
  its result was logged 61 times a second, four lines in five of a session's log; the checks are pure, so it runs
  once and keeps its answer. Kept as written.
- **The log's date** ([#164](https://github.com/VOTV-MP/Multivoid/pull/164)): a line's stamp is the local time of day alone, so the log now says its date and UTC
  offset in its header and again where either changes. Kept as written; on top, the change is also seen at a
  daylight-saving fall-back, whose hour repeats.
- **The woodchipper eats a client's prop** ([#98](https://github.com/VOTV-MP/Multivoid/pull/98)): a prop a client held or threw into a
  woodchipper was refused, because the host's copy of a prop a client drives does not simulate; now the host's chipper
  takes it as the game's would. Kept as written. On top: no client message is needed (the host sets its copy simulating
  for the chipper's own intake check, and back if it is not taken), and a drill with a held arm, a thrown arm and a red.
- **An ATV's riders** ([#92](https://github.com/VOTV-MP/Multivoid/pull/92)): a remote player driving an ATV did not sit on it on the other
  screens, and the host's kerfur that rides along was not on the ATV on every peer. Now the driver's body sits at
  the seat the game itself uses on every other screen, the kerfur rides on every peer, the same ATV the host
  names, and a joiner mid-ride sees both. Kept as written: the host running the ATV's own kerfur steps for a
  client's seat, the AnimBP seat pose, the kerfur helpers. On top: the seat and the rider are the host's and
  are announced when they change, the body and the kerfur are attached once instead of placed every frame, the
  host names the rider in the ATV's stamp instead of each peer guessing the nearest ATV, a client's game never
  invites or unseats a host-owned kerfur, and a drill with a red arm for each mechanism.
- **Containers and the hacksaw are the host's** ([#93](https://github.com/VOTV-MP/Multivoid/pull/93),
  [#94](https://github.com/VOTV-MP/Multivoid/pull/94)): a container a client broke or sawed broke only on its own screen,
  a container inside another lost its contents, a signal's photo did not travel, and a garbage container showed each
  peer its own contents. Now the host breaks it and spills its contents, the nested contents and the photo travel with
  the container, and every peer sees the host's garbage. Kept as written. On top: a client's cut is asked of the host
  before the saw finishes and runs only when granted (a refused cut shows the game's own hint), the garbage is
  announced instead of polled, a record too big is refused whole instead of cut, and drills with a red for each piece.
- **An ATV's battery** ([#140](https://github.com/VOTV-MP/Multivoid/pull/140)): a battery a client fitted into an ATV, or unscrewed from it, changed
  that client's copy only, and the host's copy, the one the save keeps, stayed as it was. Now the host judges the fit
  and the unscrew, and every peer's ATV shows the host's battery. Kept as written: the fit and the unscrew as requests,
  the battery in the host's ATV state, the game's own repaint. On top: the host spawns the battery an unscrew hands back,
  at its own charge, so no client makes one; a refused fit gives its battery back; a joiner gets the battery; and a
  drill with a red for each mechanism.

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

- **Sleep is everyone's** ([#142](https://github.com/VOTV-MP/Multivoid/pull/142)): the host's sleep sped the world
  up for players still awake. Now the host chooses: only when everyone sleeps (the default), whenever the host sleeps, or
  never. Kept as written: the rule that no awake player is sped up. On top: the three-way host setting, its speed declared
  on every sleep, wake, join, leave and setting change rather than read each tick, and a drill with a red for each mode.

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

- **The desk's back plates and a station's door** ([#135](https://github.com/VOTV-MP/Multivoid/pull/135)): a back plate's
  unbolt, take-off, put-back and bolt on the signal desk, and a transformer station's door, happened for one player only.
  Now the host judges each and every peer sees the result. Kept as written: the asks, the host's judge, the plates and
  doors sent on change and to a joiner. On top: an unbolt asks for the state it wants, every ask is answered with its
  reason and a refused one shows the game's hint, a put-back is judged on the sender's reach and hold, a client's desk
  never eats a plate the host handed back, the plates and doors are sent on the game's own updates instead of a poll,
  and a drill with a red for each judge. Handing the taken-off plate into the asker's hand is a package of its own.

- **An extinguisher's foam on every peer** ([#134](https://github.com/VOTV-MP/Multivoid/pull/134)): a spray from the hand and a runaway's
  thrust showed only on the machine that ran them. Now every peer shows each player's spray on its copy of that hand and the
  thrust on its copy of the extinguisher, a joiner is told both, and the charge is the host's count. Kept as written: the spray
  told to the host and every peer, the host's count of the charge. On top: every peer casts the game's ray from its copy of the
  sprayer's hand, so each player's own fire still goes out; a client's damage to its copy asks the host, which judges it and
  sets its own copy off; a hand change ends a spray at once; and drills with a red for each half.
- **The sky after a backrooms visit** ([#171](https://github.com/VOTV-MP/Multivoid/pull/171)): a visit hid every sun, sky light and
  fog and showed them all at its end, the night's sun included. Kept as written: only what was shown is hidden. On top: during a
  visit the day cycle's own sky writes are held and applied at its end (the once-a-second re-hide went), and a drill with a red.
- **The desk's cursor beep** ([#182](https://github.com/VOTV-MP/Multivoid/pull/182)): the coordinate cursor's loop had no falloff, so
  every peer heard it at full volume map-wide. Kept as written: the loop takes the desk's own attenuation. On top: it is marked
  done only once the attenuation took, and the probe says PASS or FAIL with a red.
- **A crouched player's steps** ([#168](https://github.com/VOTV-MP/Multivoid/pull/168), [#169](https://github.com/VOTV-MP/Multivoid/pull/169)):
  a crawling player stepped at the standing stride on every other screen. Kept as written: the pose carries a crouch bit and both
  strides follow it; the ground read on each step. On top: the ground line is a dev read, and the crawl is a drill with a red.

- **A GPU mining rig** ([#133](https://github.com/VOTV-MP/Multivoid/pull/133)): a rig's slots, GPUs, coolers, mined points and its claim ran on one machine each.
  Now the host's rig is the one rig: a client's use of an item on it and its claim are asked of the host, and every peer shows the
  host's counts, points, heat and power, a joiner included. Kept as written: the two kinds, the host running its own rig, the client
  refusing its own tick and fire debris. On top: the host checks the client's hand before a use and gives back an item it refused,
  budgets uses, claims and refunds, refuses a rig record a client did not just drop, sends state on the rig's own events instead of a
  scan, and drills with a red for each judge.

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
- **The MX robot cleaner** ([#196](https://github.com/VOTV-MP/Multivoid/pull/196)): the cleaner lane matched the plain cleaner's class
  exactly, so the MX one was never synced. Kept as written: a cleaner is any descendant of the plain one. On top: the drill runs the
  MX cleaner with a red for the exact match, and the base class is looked up once.
- **A drive box across a pocket** ([#198](https://github.com/VOTV-MP/Multivoid/pull/198)): a client's pocketed box came back empty on the
  host. Kept as written: the host remembers a gone box's rows by its key and writes them back. On top: only a box a client placed
  gets them (a new box reusing the key keeps its own), the tables end with their world, the record holds 16 rows, and drills with reds.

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
- **A portable generator's fuel and switch are the host's** ([#141](https://github.com/VOTV-MP/Multivoid/pull/141)): a client's pour into a
  portable generator, or press of its start, ran on its own copy, so the host's generator stayed empty and off while the client's ran.
  Kept as written: his probe, and the rule that a client's pour and press go to the host, which checks reach and the can, runs them,
  and sends the generator's state to everyone and every generator to a joiner; renumbered from build 295 to this tree's build, and its
  dispatch case moved to the devices family. On top: the generator takes the woodchipper's shape (the engine access in its own file,
  the state announced at the game's own `activateOutlets` and `fuelup`, a state held for a copy not bound yet, a refusal answered
  with the host's state), the host's sleep announces its time-step edges so a burning copy realigns, and a verdict drill replaces
  his probe, with a red at each leg: a plain can poured, the switch pressed and refused at the gate, a carried can the host had
  drained, a carried big can, and a joiner reading a state changed after its world was cut. Its page is [fuel-machines](../fuel-machines.md).

- **A prop on its side stops streaming** ([#186](https://github.com/VOTV-MP/Multivoid/pull/186), its turn-measure commit): a still prop lying at pitch -90 reads back a new
  yaw and roll of the same sum on every read, so the per-axis check never saw it stop and its stream ran for minutes. Kept as
  written: a turn is the angle between the two quaternions, in the drive's send check and the body push. On top: a boot selftest
  of the measure, and the rest compare's own copy of the angle folded into it. The rest of #186 waits for its own proof.

- **An Omega's outfit and its pat** ([#167](https://github.com/VOTV-MP/Multivoid/pull/167)): an Omega's outfit and a pat showed only on the copy of the player who gave them.
  Kept as written: his two commits, renumbered to this tree's build. On top: the outfit is the host's, sent when it changes and to a
  joiner instead of read twice a second; a client's put-on and take-off are asked of the host through the prop actions' request,
  judged by the game's own rules and the item really in the hand, and the put-on runs on the client only once granted, so nothing is
  lost or made twice; the pat is shown on every copy; drills with reds, and a hostile arm that forges the asks.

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
- **Duct tape mends a burst pipe** ([#205](https://github.com/VOTV-MP/Multivoid/pull/205)): the host's judge of a client's pipe repair compared the held class exactly and refused duct tape
  as "no toolbox in the hand". Kept as written: the duct tape's class is taken beside the toolbox's. On top: the flood drill mends the pipe
  with duct tape, with a red.
- **A raw patty, sausage or dough converts on the host** ([#209](https://github.com/VOTV-MP/Multivoid/pull/209)): these foods act through their own action 4, which makes another food and
  destroys the one pressed, so the prop act lane never saw it and a client converted its own copy. Kept as written: each has its own
  row, the client asks and removes its copy only on the grant, and the host runs the conversion, so the new food is the host's spawn on every
  peer; renumbered from kConvert 8 to 9 to this tree's kFamily. On top: a conversion that did not end the host's copy is counted, the
  convertible classes are counted once, the lane's pure decisions have their own file, a joiner is sent the converted food and never the
  raw one, and a drill converts each raw food with reds, one of them for the joiner.
- **The lantern prank's notepad runs on the host** ([#233](https://github.com/VOTV-MP/Multivoid/pull/233)): a client's use of the notepad ran on its copy, so the notepad went for everyone
  and the door-bashing Ariral stood on that client alone. Kept as written: the use is asked of the host and run there as a raw patty's
  conversion is, and the Ariral the notepad mints is caught at its spawn and mirrored like any follower. On top: the drill reads the
  Ariral on the host and its mirror on the client, with a red that leaves the notepad out of the spawn catch.
- **A bleeding body's blood marks reach every peer** ([#175](https://github.com/VOTV-MP/Multivoid/pull/175)): the marks a bleeding
  player's drops leave, and the blood event's, were made on one machine alone, so nobody else saw them. Kept as written: they ride
  the spill lane, the host sending its own and a client's own drops going to the host as a held spill's would, and his probe. On
  top: the marks get a replay record of their own, so a joiner sees them, a client lets fall only its own player's drops, and a
  verdict drill bleeds a body across a rejoin, with a red.
- **A black fog the host rolls reaches every client** ([#165](https://github.com/VOTV-MP/Multivoid/pull/165)): the black fog came
  on the host alone. Kept as written: the weather state carries a live black fog, a client starts its own copy at the host's start
  edge and refuses its copy's ghost spawn, his probe, and the fogs found through the object index instead of an array walk. On
  top: the bit follows the fog's own birth and end, the client's copy ends through its own fade, and the probe says a verdict on
  the client's birds and eyes, with a red and a joiner arm.
- **The picnic's warp arrows cross by place** ([#228](https://github.com/VOTV-MP/Multivoid/pull/228)): the picnic's two arrows
  were spawned on the host alone, and every joiner's census ended its loaded branches. Kept as written: the arrows cross on the
  fixture lane as a family of their own, a client binding a loaded arrow at the host's place or spawning a copy, and the host names
  its standing branches and arrows at each join; renumbered from build 316 to this tree's build. On top: the births record seeds a
  class the tick it first resolves, so the join-time sweep and its two array walks go, and a verdict drill counts the arrows across
  a rejoin, with a red.
- **The client's drone hides its sack when the host unhooks it** ([#166](https://github.com/VOTV-MP/Multivoid/pull/166), its
  first half): a client's stopped drone never ran the host's `dropSack`, so it drew a second sack. Kept as written: the client
  shows or hides its copy's sack mesh on the host's `hasSack`. On top: the mesh is set again until it takes, and the drone drill
  judges the hide, with a red. The PR's other halves wait for their own lanes.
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
- **A client's spawn-menu ATV is made by the host** ([#221](https://github.com/VOTV-MP/Multivoid/pull/221)): an ATV a client took
  from the spawn menu stood on that client alone. Kept as written: the client asks the host with its place and yaw, and the host
  makes the ATV for a sender whose world is ready, near its body, one ask in a while, and the ATV lane announces it to everyone;
  renumbered from kind 300 to 305 and from build 316 to this tree's build. On top: the client's copy is cancelled at the menu's
  spawn verb instead of removed a tick later, the host judges the ask like a cheat-menu spawn (a client whose host disallows
  cheats is refused), a refused player is told why, and a drill presses the menu as a player does, with reds.
- **Each SAT console its own terminal** ([#224](https://github.com/VOTV-MP/Multivoid/pull/224)): one claim held every SAT console,
  and a client's line ran on a terminal kept per typist. Kept as written: a terminal per console on the host, every line typed
  there run at that console's dish and server, each console's lines and busy flag on every peer and a joiner, a clashing long
  calibration refused with the other console's name, and the claim per console; build 316 dropped. On top: a line runs only for
  the player holding its console, a refused player leaves at the terminal's own enter instead of a few ticks late, the terminals
  and the shown console have files of their own, and drills hold two consoles at once and clash two calibrations, with reds.
- **The garage Soltomia on every screen** ([#238](https://github.com/VOTV-MP/Multivoid/pull/238)): the day-34 Soltomia ran
  on the host alone, so a client saw its ATV move and a sponge appear from nothing. Kept as written: the host sends its show and
  its opening, and a client's copy shows and throws with its own gameplay refused. On top: the show crosses once per Soltomia
  and never doubles a copy, its end crosses too, a joiner is shown the Soltomia that stands when it arrives, and a drill opens
  the garage the game's way (its keypad code, then the door) and proves the show, the joiner and the end, each with a red.
- **The tower panel asked again forever** ([#217](https://github.com/VOTV-MP/Multivoid/pull/217), reported): a client re-asked
  a coordinate tower's panel every two seconds. The report led to the root: the re-ask came from a two-second poll, and the
  panel now converges on the host's row and on its own montage's end, with a failed ask said once. The back-off was not taken.
- **A light's or the hot plate's switch** ([#249](https://github.com/VOTV-MP/Multivoid/pull/249)): a lamp, a wall light, a spotlight,
  the beacon and the hot plate flipped their switch on the presser's machine alone. Kept as written: the host sends each
  change with the plate's heat level, and every switch to a joiner. On top: a client's press is refused where it enters and
  asked of the host, judged by the project's intent queue and reach, a refusal answered with the host's state; the lamps'
  save records do not write the switch on the host; and a drill presses seven props, refuses a far ask, keeps a forged
  record and rejoins, each with a red.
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
- **A monster's or a body's blood, and a poo's splat, on every peer** ([#259](https://github.com/VOTV-MP/Multivoid/pull/259), [#269](https://github.com/VOTV-MP/Multivoid/pull/269)): the world's blood marks and
  a poo's splat landed on each peer by itself. Kept as written: the host's marks cross on the spill lane, and a client's
  step on a poo is told to the host. On top: every mark is matched to one decal on a joiner, so the twin marks the game's
  save collapses come back; the host keeps its marks for a rejoiner when its last client leaves; a decal class a joiner
  lacks is loaded from the lane's own table; and a drill lays blood, poo and a step and rejoins, each with a red, and
  measures one cleaned twin on both peers.
- **A second player on the ATV** ([#116](https://github.com/VOTV-MP/Multivoid/pull/116)): only one player could ride an ATV. The request let a
  second player take the spot behind the driver, judged by the host, seated by the game's own chair sit on a sit box the mod puts on
  the ATV. Kept: that sit, the box, the ask through the seat request and the rider's collision while it sits. On top: three seats from
  petmav's request, one table for both, a rider whose sit is only started on the host's yes, a seat freed for every reason in one
  place, a kerfur and a player side by side, a joiner who finds a seated rider, and a drill with a red for each rule.
- **A ping of a spot** ([#414](https://github.com/VOTV-MP/Multivoid/pull/414)): a player could not show the others a place. The
  request's key press traced the view and marked the point it met on every screen, through the host. Kept: the ask and the host's
  answer with their pace, the ray and its miss at the map's bounds, the three ripples in the name's colour, the edge arrow, the four
  seconds and the frame measure. On top: the marks in the game's own widgets, B on the Binds screen in place of a tap of Alt, a
  refusal under every screen that holds input, the point held to the wire's bound, a ping from an ATV's seat, and a mark that ends
  with its player's leave.
- **A zombie's one skin and its climb** ([#485](https://github.com/VOTV-MP/Multivoid/pull/485)): each player saw another zombie, standing
  in plain view before it had risen. The request sent the skin's place in the game's own list, hid a buried copy and let the copy
  play its own rise with the host's step allowed on it. Kept: all three, and the drill's question at each copy's birth and end of
  climb. On top: the skin, the gait and the helmet as rows of one look table for every creature, a copy born hidden, a climb that a
  player who joins in its middle picks up where it stands, and the host's collision told as it is.
- **A hound's dig-out and its hit sound** ([#481](https://github.com/VOTV-MP/Multivoid/pull/481)): a client saw a fossilhound before it dug
  itself out, and a hit on it was silent. The request hid the copy until the host's hound showed, told a joiner of the ones already
  out, and sounded a hit for everyone. Kept: that order and the joiner's answer. On top: both travel with the shows and looks every
  creature shares, and a hit swung by a client's own hand is proven too.
- **A Krampus that stabbed whoever stood by its copy** ([#429](https://github.com/VOTV-MP/Multivoid/pull/429)): a guest's copy of
  the Krampus ran its whole Blueprint, and its stab sphere punched that machine's own player. The request refused the copy's graph
  and redid what its start shows, the mesh's place and the arrival hint. Kept: the cause, the refusal and those two. On top: the
  copy is one more row of the table every creature shares and keeps its own footsteps, and the host's Krampus stabs the player who
  walked into it.
- **The Duende is the host's** ([#461](https://github.com/VOTV-MP/Multivoid/pull/461)): a guest's copy of the Mushroom Duende ran
  its own Blueprint, so it woke by its own rolls and radius and not when the host's did, and the host's punch never reached a
  guest. The request refused the copy's graph whole, sent the host's landing, wake and voices to every player and to a joiner, and
  delivered the punch. Kept: the cause, the refusal and the punch. On top: the landing, the pose and the voices travel with the
  shows and looks every creature shares, and the copy keeps its own footsteps.
- **An Ariral that robs a guest as it robs the host** ([#399](https://github.com/VOTV-MP/Multivoid/pull/399)): the host's following
  Ariral found nothing in a guest's hand and punched them, and a guest's own copy of it took their food and hit them besides. The
  request found both causes and had the owner of the hand drop the food. Kept: the causes and that drop. On top: it holds for
  anything a guest holds, not food alone, the host asks and waits for the drop, and what the Ariral carries moves on every screen.
- **One living Erie for everybody** ([#386](https://github.com/VOTV-MP/Multivoid/pull/386)): an Erie that was laid down or a plush
  that turned grew a living Erie in every player's game, each with its own rolls, thefts and drags. The request found every body
  that bears one, refused them on a guest, and asked the host for a guest's feed, hit and cut. Kept: all of that. On top: the
  births follow the one rule for every creature, an Erie that already stands reaches a joiner, a feed costs the guest its item
  only once the Erie has eaten it, and each act has a drill.
- **A dead player lies on the other screens** ([#489](https://github.com/VOTV-MP/Multivoid/pull/489)): the bit of a player's pose that says it has fallen left
  a death out, so the others saw a player who died stand there until it woke. Kept as written: the one condition. On top: the
  request's drill judges by the peers' own words and what a viewer sees, where it waited on clocks, and it has a red.
- **A search made anew for each pushed prop** ([#480](https://github.com/VOTV-MP/Multivoid/pull/480)): a prop that moved beside a player asked whether an
  ATV carries it, and each question walked every class in the game, over a millisecond on the client. Kept: the finding and its timer. Done
  otherwise: the classes are remembered in the ATV search itself, so every caller has it, and the watch keeps no list of its own.
- **A client's vacuum takes in what it pulls** ([#479](https://github.com/VOTV-MP/Multivoid/pull/479)): the pull is the client's own hold on the
  thing, and the host refused the take because its copy stood still under that very hold. The request found that and let a client's
  hold count as moving it. Kept: that. Done otherwise: only the hold of the player who asks counts, as a second player could
  otherwise take what the first one pulls; and its drill now has two guests, and a host alone.
- **A killer wisp that took the wrong player** ([#490](https://github.com/VOTV-MP/Multivoid/pull/490)): the host picks whom a wisp hunts, but the pick was only written down, which
  starts no walk, and the wisp's own question whether it can reach its prey always asks about the host. So a wisp sent after a
  guest wandered, and killed the host beside it. Kept: both findings and their cures, the walk begun after each pick and the
  question answered no while the prey is a guest. Added: a victim is left alone until it has died, lives again and its
  protection is over, and the wisp goes when its hunt is over.
- **A death nobody else was told of** ([#398](https://github.com/VOTV-MP/Multivoid/pull/398)): some of the game's ways to die leave the health as it was, so the other players'
  games took the dead for living. Kept: the finding. Done otherwise: no new sign crosses, a dead player's health is sent as 0. The
  same request found that a Bad Sun's death left its black game-over screen standing after the revive. Kept: that the revive takes it down.
- **What waits for a sleeper** ([#410](https://github.com/VOTV-MP/Multivoid/pull/410)): the bed event, the treehouse sleep and a dreamer stand on the host and answered
  the host's player alone, so a guest who slept never lived one. Kept: that the host runs a wake event for the guest who woke, that every guest
  is told the waiting dream, and that a nightmare's claim of it is judged. Done otherwise: which bed moves, that every screen sees it
  move, that a death or a leave is no wake, and that a guest's game bears no copy.
- **A picked kerfur colour everyone sees** ([#189](https://github.com/VOTV-MP/Multivoid/pull/189)): a gamer or coloured kerfur would not turn on for a guest, and a colour one
  player picked stayed on that screen. Kept: the finding for all three, the Omega, its box and the older coloured robot. Done otherwise: a guest's
  pick is asked of the host, whose colour is told to everyone and to a joiner.
- **A kerfur beside the ATV** ([#573](https://github.com/VOTV-MP/Multivoid/pull/573)): the game's sit traces from the player to the seat and ignores the ATV alone, so a kerfur standing there
  made the seat unreachable. Kept as written, with its drill: the kerfurs beside the seat do not collide while that one call runs.
- **A blast for everyone** ([#528](https://github.com/VOTV-MP/Multivoid/pull/528)): a gas can or bomb barrel a guest broke was gone without a blast. Kept: its lethal hit goes the way of a
  container's, and the host's copy blasts. Added: one thrown far from the guest blasts too.
- **A spawner's one TV** ([#530](https://github.com/VOTV-MP/Multivoid/pull/530)): a guest's copy of the TV spawner rolled a TV of its own beside the host's. Kept as written, with its drill.
- **Paper from a torn sheet** ([#531](https://github.com/VOTV-MP/Multivoid/pull/531)): what a guest's pencil made of a sheet stood on that machine alone. Kept as written, with its drill.
- **A nailed prop stays** ([#540](https://github.com/VOTV-MP/Multivoid/pull/540)): a guest could carry or push what is nailed down. Kept: the host asks the nails. Added: a guest's swing
  does not move it either, and the host's own hand still takes it, as in the single game.
- **What a body leaves** ([#512](https://github.com/VOTV-MP/Multivoid/pull/512)): a guest's poo and kidney stone reached nobody else. Kept as written, with its three-player drill.
- **Cups and jars** ([#464](https://github.com/VOTV-MP/Multivoid/pull/464)): a drunk coffee's cup and a jar washed at the second water stayed on one machine. Kept as written.
- **Mining** ([#465](https://github.com/VOTV-MP/Multivoid/pull/465)): a guest's ore was theirs alone, and the host never counted the hit; a crystal and a vein rolled differently for everyone. Kept.
- **A full floppy box** ([#477](https://github.com/VOTV-MP/Multivoid/pull/477)): a box taken out of the inventory with discs in it looked empty to the others. Kept as written, with its drill.
- **The secret wall** ([#457](https://github.com/VOTV-MP/Multivoid/pull/457)): a guest's swing never broke it. Kept: the host runs the hit. Added: a radiator or TV a guest hits moves for everyone.
- **Every open container** ([#484](https://github.com/VOTV-MP/Multivoid/pull/484)): bowls, plates, baskets and shelves held other things on each machine. Kept: the host's contents for all of them.
  Added: the buckets, and the place of each thing in its container.
- **A skin that muffled its wearer** ([#505](https://github.com/VOTV-MP/Multivoid/pull/505)): a skin's own collision shape stood between a driver's ear and the engine, and the game played the
  engine far quieter. Kept as written: both bodies ignore the sound channel. Added: its drill waits on what the game shows, not on seconds.
- **A metal detector across the map** ([#526](https://github.com/VOTV-MP/Multivoid/pull/526)): another player's beep had no falloff. Kept as written, with its drill: it ends at 20 m.
- **A guest's lift, lever and wheel bolt** ([#574](https://github.com/VOTV-MP/Multivoid/pull/574)): the host runs them for a guest, and their sounds played in the host's ear wherever the host
  stood. Kept as written: they sound at the device. Added: the drill looks at the guest's copy in place of a sleep.
- **Tools in use** ([#509](https://github.com/VOTV-MP/Multivoid/pull/509)): the others heard no welder, saw or gravity gun. Kept: which sounds go out, looked up without case. Done otherwise:
  one table for all the players' sounds, the small ones heard only near, and the same table on every machine whatever the spelling.
- **Falls, hurts and drowning** ([#510](https://github.com/VOTV-MP/Multivoid/pull/510)): nobody else heard them. Kept: the six sounds, placed at the player. Done otherwise: the one table.
- **A mined vein and a safe's dial** ([#511](https://github.com/VOTV-MP/Multivoid/pull/511)): only the player at them heard them. Kept: the nine sounds, placed at the thing. Done
  otherwise: the one table, and the dial is heard only near.
- **A player on a chair** ([#552](https://github.com/VOTV-MP/Multivoid/pull/552)): the body stood in the seat, and two players could take one. Kept: the host files who sits where, the others
  hang the body on their own copy, and a taken, held or far seat is refused. Added: the newest of several quick sits is the one judged,
  a refusal names the taken seat, and a host whose last guest leaves keeps its own.
- **A long page in the hand** ([#532](https://github.com/VOTV-MP/Multivoid/pull/532)): the others saw a blank paper. Kept as written: the longer bound. Added: its drill reads the page's length.
- **The kavotia and Igetis guns' beam** ([#405](https://github.com/VOTV-MP/Multivoid/pull/405)): no player saw it, not even the shooter. Kept: the beam on the shooter's gun and on every
  watcher's copy of it. Added: the beam's asset is looked up again when a new world has let it go.
- **A new name in a session** ([#500](https://github.com/VOTV-MP/Multivoid/pull/500)): it waited for the next join. Kept: the ask, the host's check, its pace and the line that tells everyone.
  Added: a muted player's new name waits for the end of the mute.
- **The RPG's rocket and aim laser** ([#570](https://github.com/VOTV-MP/Multivoid/pull/570)): the others saw neither the guided turns nor the laser. Kept: both, the host's checks and the
  joiner's view of a rocket in flight, six commits in one. Added: a rocket whose end got lost leaves the others' screens after five seconds.
- **The flesh rain** ([#523](https://github.com/VOTV-MP/Multivoid/pull/523)): each machine rolled its own, and the host's fell about the host alone. Kept: the host's roll, the intro for everyone and a rain about each far guest.
  Added: a joiner's own rain, one that ends with its guest, and none of these in the host's save.
- **A joiner in a flesh rain** ([#527](https://github.com/VOTV-MP/Multivoid/pull/527)): the others did not see them until the rain ended. Kept: what the host streams no longer delays them. Added: what their own save still loads does.
