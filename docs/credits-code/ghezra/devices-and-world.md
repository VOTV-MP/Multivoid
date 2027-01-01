# Ghezra: devices, vehicles, the world and the mod itself

One contributor's code, from the [credit ledger](../../credits.md#the-ledger); the other pages are named on [Ghezra's page](../ghezra.md).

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
- **Room for more message kinds** ([#117](https://github.com/VOTV-MP/Multivoid/pull/117)): the reliable lane named a message's kind in one byte, and
  its 256 values were nearly spent. The kind now takes two bytes in the header's first pad byte, so the header
  stays eight bytes and every existing kind is the same bytes on the wire. Kept as written; on top, every
  per-kind table and check covers the new space, a kind past it is said once instead of vanishing, and the
  CI drill and the kind gate read the wider enum.
- **A zip disk dropped in the drone sack** ([#111](https://github.com/VOTV-MP/Multivoid/pull/111)): a client's
  disk dropped into the drone sack was filed on that client only, and the sack's call destroyed the prop,
  taking the host's copy with it unsold. Now the client's put from the sack is cancelled and the host, which
  runs the same overlap, files it. Kept as written; on top, the cancel lists none of its callers: on a
  client every overlap put into a shared container is cancelled, the roomba's own pickup the one named
  exception, and the drone sack drill's arm 2 carries its prop over the sack and says its verdict.
- **One timer clear for six callers** ([#105](https://github.com/VOTV-MP/Multivoid/pull/105)): six hand-built copies of the engine's timer clear became one helper. Kept as
  written; on top, the helper resolves the engine's function on every call until it
  is found, so no caller can read another caller's failed attempt as its own.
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
- **The cargo lift** ([#118](https://github.com/VOTV-MP/Multivoid/pull/118)): the cargo lift moved on each peer alone,
  so a client could ride a lift the host never moved; now the lift is the host's, on every
  peer, and a client's press is asked of the host. Kept as written: the host as the lift's one
  author. On top: a refused press answered, a client's copy that never reverses on its own, the
  kinds renumbered onto the two-byte range, and a drill with a red.
- **A fuse or an upgrade a client installs from its hand** ([#110](https://github.com/VOTV-MP/Multivoid/pull/110)): a client's fuse insert or generator upgrade from its hand was refused and rolled back above the easiest difficulties, because the host only took an install against a spend it saw in the world; now the host takes it against the hand the client holds.
  Kept as written; on top, the two time windows became the hand lane's own facts (the last held item and one use per hold, judged as the request arrives, the judge the ATV already used), an item pays for one install only, and the drills prove a forged and a doubled install refused.
- **The refiner's cap label** ([#106](https://github.com/VOTV-MP/Multivoid/pull/106)): the refiner's cap label (the cap button's tag and the screen's
  level) showed a different level on each peer; now every peer repaints its own label from the
  synced cap level and module, a joiner included. Kept as written: the repaint at the cap press
  and the module plug. On top: an owed repaint runs at the desk's own BeginPlay instead of a poll,
  the label is repainted once when the lane starts, and a drill with a red for the repaint.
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
- **An ATV's battery** ([#140](https://github.com/VOTV-MP/Multivoid/pull/140)): a battery a client fitted into an ATV, or unscrewed from it, changed
  that client's copy only, and the host's copy, the one the save keeps, stayed as it was. Now the host judges the fit
  and the unscrew, and every peer's ATV shows the host's battery. Kept as written: the fit and the unscrew as requests,
  the battery in the host's ATV state, the game's own repaint. On top: the host spawns the battery an unscrew hands back,
  at its own charge, so no client makes one; a refused fit gives its battery back; a joiner gets the battery; and a
  drill with a red for each mechanism.

- **The desk's back plates and a station's door** ([#135](https://github.com/VOTV-MP/Multivoid/pull/135)): a back plate's
  unbolt, take-off, put-back and bolt on the signal desk, and a transformer station's door, happened for one player only.
  Now the host judges each and every peer sees the result. Kept as written: the asks, the host's judge, the plates and
  doors sent on change and to a joiner. On top: an unbolt asks for the state it wants, every ask is answered with its
  reason and a refused one shows the game's hint, a put-back is judged on the sender's reach and hold, a client's desk
  never eats a plate the host handed back, the plates and doors are sent on the game's own updates instead of a poll,
  and a drill with a red for each judge. Handing the taken-off plate into the asker's hand is a package of its own.

- **The sky after a backrooms visit** ([#171](https://github.com/VOTV-MP/Multivoid/pull/171)): a visit hid every sun, sky light and
  fog and showed them all at its end, the night's sun included. Kept as written: only what was shown is hidden. On top: during a
  visit the day cycle's own sky writes are held and applied at its end (the once-a-second re-hide went), and a drill with a red.
- **The desk's cursor beep** ([#182](https://github.com/VOTV-MP/Multivoid/pull/182)): the coordinate cursor's loop had no falloff, so
  every peer heard it at full volume map-wide. Kept as written: the loop takes the desk's own attenuation. On top: it is marked
  done only once the attenuation took, and the probe says PASS or FAIL with a red.
- **A GPU mining rig** ([#133](https://github.com/VOTV-MP/Multivoid/pull/133)): a rig's slots, GPUs, coolers, mined points and its claim ran on one machine each.
  Now the host's rig is the one rig: a client's use of an item on it and its claim are asked of the host, and every peer shows the
  host's counts, points, heat and power, a joiner included. Kept as written: the two kinds, the host running its own rig, the client
  refusing its own tick and fire debris. On top: the host checks the client's hand before a use and gives back an item it refused,
  budgets uses, claims and refunds, refuses a rig record a client did not just drop, sends state on the rig's own events instead of a
  scan, and drills with a red for each judge.

- **The MX robot cleaner** ([#196](https://github.com/VOTV-MP/Multivoid/pull/196)): the cleaner lane matched the plain cleaner's class
  exactly, so the MX one was never synced. Kept as written: a cleaner is any descendant of the plain one. On top: the drill runs the
  MX cleaner with a red for the exact match, and the base class is looked up once.
- **A drive box across a pocket** ([#198](https://github.com/VOTV-MP/Multivoid/pull/198)): a client's pocketed box came back empty on the
  host. Kept as written: the host remembers a gone box's rows by its key and writes them back. On top: only a box a client placed
  gets them (a new box reusing the key keeps its own), the tables end with their world, the record holds 16 rows, and drills with reds.

- **A portable generator's fuel and switch are the host's** ([#141](https://github.com/VOTV-MP/Multivoid/pull/141)): a client's pour into a
  portable generator, or press of its start, ran on its own copy, so the host's generator stayed empty and off while the client's ran.
  Kept as written: his probe, and the rule that a client's pour and press go to the host, which checks reach and the can, runs them,
  and sends the generator's state to everyone and every generator to a joiner; renumbered from build 295 to this tree's build, and its
  dispatch case moved to the devices family. On top: the generator takes the woodchipper's shape (the engine access in its own file,
  the state announced at the game's own `activateOutlets` and `fuelup`, a state held for a copy not bound yet, a refusal answered
  with the host's state), the host's sleep announces its time-step edges so a burning copy realigns, and a verdict drill replaces
  his probe, with a red at each leg: a plain can poured, the switch pressed and refused at the gate, a carried can the host had
  drained, a carried big can, and a joiner reading a state changed after its world was cut. Its page is [fuel-machines](../../fuel-machines.md).

- **Duct tape mends a burst pipe** ([#205](https://github.com/VOTV-MP/Multivoid/pull/205)): the host's judge of a client's pipe repair compared the held class exactly and refused duct tape
  as "no toolbox in the hand". Kept as written: the duct tape's class is taken beside the toolbox's. On top: the flood drill mends the pipe
  with duct tape, with a red.
- **The lantern prank's notepad runs on the host** ([#233](https://github.com/VOTV-MP/Multivoid/pull/233)): a client's use of the notepad ran on its copy, so the notepad went for everyone
  and the door-bashing Ariral stood on that client alone. Kept as written: the use is asked of the host and run there as a raw patty's
  conversion is, and the Ariral the notepad mints is caught at its spawn and mirrored like any follower. On top: the drill reads the
  Ariral on the host and its mirror on the client, with a red that leaves the notepad out of the spawn catch.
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
- **The tower panel asked again forever** ([#217](https://github.com/VOTV-MP/Multivoid/pull/217), reported): a client re-asked
  a coordinate tower's panel every two seconds. The report led to the root: the re-ask came from a two-second poll, and the
  panel now converges on the host's row and on its own montage's end, with a failed ask said once. The back-off was not taken.
- **A light's or the hot plate's switch** ([#249](https://github.com/VOTV-MP/Multivoid/pull/249)): a lamp, a wall light, a spotlight,
  the beacon and the hot plate flipped their switch on the presser's machine alone. Kept as written: the host sends each
  change with the plate's heat level, and every switch to a joiner. On top: a client's press is refused where it enters and
  asked of the host, judged by the project's intent queue and reach, a refusal answered with the host's state; the lamps'
  save records do not write the switch on the host; and a drill presses seven props, refuses a far ask, keeps a forged
  record and rejoins, each with a red.
- **A guest's lift, lever and wheel bolt** ([#574](https://github.com/VOTV-MP/Multivoid/pull/574)): the host runs them for a guest, and their sounds played in the host's ear wherever the host
  stood. Kept as written: they sound at the device. Added: the drill looks at the guest's copy in place of a sleep.
- **The flesh rain** ([#523](https://github.com/VOTV-MP/Multivoid/pull/523)): each machine rolled its own, and the host's fell about the host alone. Kept: the host's roll, the intro for everyone and a rain about each far guest.
  Added: a joiner's own rain, one that ends with its guest, and none of these in the host's save.
- **The Hole Repair** ([#551](https://github.com/VOTV-MP/Multivoid/pull/551)): only the host had the room, its device, the guards and the Igetis. Kept as
  written: everyone has the same ones, the guards hunt guests too, and the end waits for a guest who is there. Added: a
  joiner sees the Igetis walk, a guard lets go of a guest who is gone, and a shot ends at the host's body.
- **The repeater toy's voice** ([#291](https://github.com/VOTV-MP/Multivoid/pull/291)): the toy recorded and played on one
  machine alone. Kept: the player's voice as the recording, heard by everyone from the toy. Changed: it stays on its
  speaker's computer, and the host decides who holds the toy.
- **A joiner in a flesh rain** ([#527](https://github.com/VOTV-MP/Multivoid/pull/527)): the others did not see them until the rain ended. Kept: what the host streams no longer delays them. Added: what their own save still loads does.
- **Another player at a console** ([#501](https://github.com/VOTV-MP/Multivoid/pull/501)): anybody's step up to one turned your terminal to it. Kept: only your own step counts. Added: a console
  remembers what your terminal showed at it, and a step is told apart the same way after the session's end.
- **One console, one screen** ([#502](https://github.com/VOTV-MP/Multivoid/pull/502)): help, jokes and errors stayed with the player who typed. Kept. Added: a muted player's words are not shown.
- **A broken device's alert** ([#491](https://github.com/VOTV-MP/Multivoid/pull/491)): it was missed by whoever had another console up. Kept as written: a line on every terminal.
- **The server alarm** ([#538](https://github.com/VOTV-MP/Multivoid/pull/538)): only the host's game rang it. Kept. Added: the drill asks each guest's own sound whether it started.
- **A quiet end under Wine** ([#503](https://github.com/VOTV-MP/Multivoid/pull/503)): a failed thread call ended the game without a word. Kept: it becomes an error that can be caught.
  Done otherwise: only the game's and the loader's own calls are taken.
- **Two drills that read too early** ([#384](https://github.com/VOTV-MP/Multivoid/pull/384)): they now wait for what they read. Kept as written.
- **Washing the ATV and its wheels** ([#554](https://github.com/VOTV-MP/Multivoid/pull/554), [#555](https://github.com/VOTV-MP/Multivoid/pull/555)):
  the dirt came back, or went for one player only. Kept, with both drills. Added: a refused wash gives the dirt back.
- **Sinks, showers and toilets** ([#557](https://github.com/VOTV-MP/Multivoid/pull/557)): a wash was one player's. Kept as written.
- **The zero gravity event** ([#261](https://github.com/VOTV-MP/Multivoid/pull/261), [#549](https://github.com/VOTV-MP/Multivoid/pull/549)): a guest
  saw nothing of it. Ghezra had it working for guests first; main has a version of its own.
- **The world's events** ([#476](https://github.com/VOTV-MP/Multivoid/pull/476), [#548](https://github.com/VOTV-MP/Multivoid/pull/548),
  [#568](https://github.com/VOTV-MP/Multivoid/pull/568), [#575](https://github.com/VOTV-MP/Multivoid/pull/575)): the teleport chamber, the oil prank's stains,
  the basalt pillars and the ghost car were each machine's own, or the host's alone. Kept, with their drills. Added: a tall pillar can be struck anywhere along its height.
- **The lightning rod** ([#520](https://github.com/VOTV-MP/Multivoid/pull/520)): a guest's strike stayed on its own screen. Kept: the ask to the host. Changed: the host traces the line itself.
- **The radar panel's modules** ([#412](https://github.com/VOTV-MP/Multivoid/pull/412)): first to share them. `main` has them by [#516](https://github.com/VOTV-MP/Multivoid/pull/516).
- **The cameras of the base's laptop** ([#285](https://github.com/VOTV-MP/Multivoid/pull/285)): a camera's light, aim and name, and
  the camera on a TV, were one player's. Ghezra found all four and had each working. Kept: what is shared, and that the
  host decides. Changed: one lane in place of three, and only the player at the laptop may ask.
- **The cash machine** ([#559](https://github.com/VOTV-MP/Multivoid/pull/559)): a guest's withdrawal and deposit are run by the host. Kept: both asks and the
  drill. Changed: a bill is paid after it is gone from the hand, so one put away in that moment is kept. Added: a refusal
  is heard, and the machine's late line goes to whoever used it.
- **An award's points** ([#560](https://github.com/VOTV-MP/Multivoid/pull/560)): a guest's achievement or advancement pays into the shared balance, once per
  save. Kept: the claim, the host's own table and the once. Changed: the list of paid ones is a file of the save's own,
  written once an award is paid. Added: everyone reads who earned it.
- **A sled, a seat and the physgun** ([#550](https://github.com/VOTV-MP/Multivoid/pull/550)): what a guest rode or held in the beam moved on
  one screen. Kept: the player who rides or holds it moves it for all. Added: a settling seat can be taken over, and the host lets go when
  its own ride ends.
- **The skull ritual** ([#417](https://github.com/VOTV-MP/Multivoid/pull/417)): each machine counted its own skulls, so a guest's ritual began alone or never. Kept: the host's
  zone decides, and a joiner is sent how far it is. Added: the ritual ends for everybody at once with one reward, and the
  portal takes only its own player on each machine.
- **The blood skeleton, the steppers and the Rozital ship** ([#469](https://github.com/VOTV-MP/Multivoid/pull/469)): each ran on one machine. Kept: the host's run is
  everybody's, and a guest's own is refused. Changed: a stepper is known by its path. Added: a joiner who comes in as the
  ship attacks is told.
- **A time clock's world speed** ([#445](https://github.com/VOTV-MP/Multivoid/pull/445)): it stayed on the host. Kept whole: every guest's world runs at it, after a rest
  and for a joiner too. Added: a drill arm in which a guest turns the clock.
- **A rifle and a lemonade in a guest's hand** ([#595](https://github.com/VOTV-MP/Multivoid/pull/595)): they went off for nobody. Kept whole: the ask,
  judged by the hand the host knows. Added: a lit explosive's fuse is counted by its holder alone, and the antique
  grenade asks as well.
- **The fossil boar war's rumble** ([#424](https://github.com/VOTV-MP/Multivoid/pull/424)): the two far sounds and the shake ran on the host alone.
  Kept: the sounds and the shake. Changed: a guest shakes at its own camera, as the game does on the host.
- **The hill roller's rumble** ([#471](https://github.com/VOTV-MP/Multivoid/pull/471)): the props rolled in silence for guests. Kept: the host's word at
  the spawn and the sound read from the class's own component.
- **The angry church** ([#419](https://github.com/VOTV-MP/Multivoid/pull/419)): each guest's church kept the anger and harvests it had loaded. Kept:
  the state sent and shown with the church's own eyes. Changed: read after the calls that change it. Added: the scream,
  a joiner's state, and a guest's church that does not strike by itself.
- **The Ariral ship and the Antibreather's cave** ([#170](https://github.com/VOTV-MP/Multivoid/pull/170)): the ship over the signal lab showed on the
  host alone, and each machine's cave rock went its own way. Kept: both driven by the host, and no mails of a guest's
  own from its ship. Done otherwise: the host's word rides the event cue lane, and the cave reads the player nearest it.
- **The Halloween pumpkins** ([#486](https://github.com/VOTV-MP/Multivoid/pull/486)): each machine hid its own pumpkins and kept its own count. Kept:
  one set with one count, the host's, and a guest's take run on the host. Added: each guest's game hints and laughs at a
  take, and the horde is the host's.
- **The Easter event** ([#556](https://github.com/VOTV-MP/Multivoid/pull/556)): each machine ran its own rocket, ominous
  bunny and egg hunt. Kept: one bunny, the host's, and a guest's talk and eggs asked of it. Added: the angry bunny goes
  for the nearest player, its lasers hurt a guest and are seen, and a hit whose hitter a guest has no copy of lands.
