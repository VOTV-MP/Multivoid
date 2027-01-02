# Ghezra: players and creatures

One contributor's code, from the [credit ledger](../../credits.md#the-ledger); the other pages are named on [Ghezra's page](../ghezra.md).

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
- **A vent crawl every peer sees** ([#78](https://github.com/VOTV-MP/Multivoid/pull/78)): the crawler's crawl, doors and keypads already crossed,
  but what its own graph plays -- the vent steps, the crawl's steps, the metal break and burst, the
  signal room door's power and the vent's swing -- played on the host alone. The host now cues each
  peer when its box is entered, and every client plays the sequence itself. Kept as written; on top,
  a joiner is told where a crawl stands (one host-only kind, build 269) and finds the vent at the
  host's own end pose, the host's record of the crawl outlives its last client leaving, and the
  three times cite the blueprint's own delays. The drill was moved onto the shared helpers, walks
  into the box instead of teleporting, and rejoins after the crawl.
- **One set of ambient creatures** ([#83](https://github.com/VOTV-MP/Multivoid/pull/83)): each peer's spawners rolled their own deer, walking
  trees, hexahive and sus holes, and beehive branches. A client's spawners lose their tick and its
  beehive timer is paused; the host's deer and trees are mirrored by the npc lane, a tree's size and
  landing cross as one kind, and holes and branches cross by place as another (two kinds, build 273).
  Kept as written, except the host-side sus-hole roll around each client, which was not adopted; on
  top, a client's spawners are refused at the script gate, a sus hole is its player's roll made by the
  host, a branch is bound by its nest's birth key and the join ends the census, the ambient actors end
  at their end of play, a deer's mirror keeps its tick on a refreshed floor, and the drills were moved
  onto the shared helpers with a host verdict.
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
- **A drill keeps its players fed and rested** ([#100](https://github.com/VOTV-MP/Multivoid/pull/100)): a long drill's players fainted from hunger and sleep before it ended. Kept as
  the idea; on top, it became a dev switch of the existing vitals keepalive, so each
  player refills its own food and sleep through the game's vitals, with no second
  helper beside it.
- **A joiner's empty equipment slots** ([#114](https://github.com/VOTV-MP/Multivoid/pull/114)): a joiner's empty equipment slots were written as zeroed structs the game never
  reads as free, so a player could wear nothing new. Kept as written; on top, the
  blank is read from the save object's own defaults rather than typed, and the drill
  fails only on the game's own "Not enough space" answer.
- **A client's own nightmare** ([#125](https://github.com/VOTV-MP/Multivoid/pull/125)): a nightmare was the host's alone; now a
  client sleeping in a bed rolls its own nightmare, once per rest, from the bed's own odds, and
  its puppet hides on the other peers while it dreams. Kept as written: the game's own wakeup
  and dream calls. On top: the roll and the hide ride the sleep lane's events, and a drill
  with a red for the roll and the hide.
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
- **An ATV's riders** ([#92](https://github.com/VOTV-MP/Multivoid/pull/92)): a remote player driving an ATV did not sit on it on the other
  screens, and the host's kerfur that rides along was not on the ATV on every peer. Now the driver's body sits at
  the seat the game itself uses on every other screen, the kerfur rides on every peer, the same ATV the host
  names, and a joiner mid-ride sees both. Kept as written: the host running the ATV's own kerfur steps for a
  client's seat, the AnimBP seat pose, the kerfur helpers. On top: the seat and the rider are the host's and
  are announced when they change, the body and the kerfur are attached once instead of placed every frame, the
  host names the rider in the ATV's stamp instead of each peer guessing the nearest ATV, a client's game never
  invites or unseats a host-owned kerfur, and a drill with a red arm for each mechanism.
- **Sleep is everyone's** ([#142](https://github.com/VOTV-MP/Multivoid/pull/142)): the host's sleep sped the world
  up for players still awake. Now the host chooses: only when everyone sleeps (the default), whenever the host sleeps, or
  never. Kept as written: the rule that no awake player is sped up. On top: the three-way host setting, its speed declared
  on every sleep, wake, join, leave and setting change rather than read each tick, and a drill with a red for each mode.

- **A crouched player's steps** ([#168](https://github.com/VOTV-MP/Multivoid/pull/168), [#169](https://github.com/VOTV-MP/Multivoid/pull/169)):
  a crawling player stepped at the standing stride on every other screen. Kept as written: the pose carries a crouch bit and both
  strides follow it; the ground read on each step. On top: the ground line is a dev read, and the crawl is a drill with a red.

- **An Omega's outfit and its pat** ([#167](https://github.com/VOTV-MP/Multivoid/pull/167)): an Omega's outfit and a pat showed only on the copy of the player who gave them.
  Kept as written: his two commits, renumbered to this tree's build. On top: the outfit is the host's, sent when it changes and to a
  joiner instead of read twice a second; a client's put-on and take-off are asked of the host through the prop actions' request,
  judged by the game's own rules and the item really in the hand, and the put-on runs on the client only once granted, so nothing is
  lost or made twice; the pat is shown on every copy; drills with reds, and a hostile arm that forges the asks.

- **A bleeding body's blood marks reach every peer** ([#175](https://github.com/VOTV-MP/Multivoid/pull/175)): the marks a bleeding
  player's drops leave, and the blood event's, were made on one machine alone, so nobody else saw them. Kept as written: they ride
  the spill lane, the host sending its own and a client's own drops going to the host as a held spill's would, and his probe. On
  top: the marks get a replay record of their own, so a joiner sees them, a client lets fall only its own player's drops, and a
  verdict drill bleeds a body across a rejoin, with a red.
- **The garage Soltomia on every screen** ([#238](https://github.com/VOTV-MP/Multivoid/pull/238)): the day-34 Soltomia ran
  on the host alone, so a client saw its ATV move and a sponge appear from nothing. Kept as written: the host sends its show and
  its opening, and a client's copy shows and throws with its own gameplay refused. On top: the show crosses once per Soltomia
  and never doubles a copy, its end crosses too, a joiner is shown the Soltomia that stands when it arrives, and a drill opens
  the garage the game's way (its keypad code, then the door) and proves the show, the joiner and the end, each with a red.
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
- **What a body leaves** ([#512](https://github.com/VOTV-MP/Multivoid/pull/512)): a guest's poo and kidney stone reached nobody else. Kept as written, with its three-player drill.
- **A skin that muffled its wearer** ([#505](https://github.com/VOTV-MP/Multivoid/pull/505)): a skin's own collision shape stood between a driver's ear and the engine, and the game played the
  engine far quieter. Kept as written: both bodies ignore the sound channel. Added: its drill waits on what the game shows, not on seconds.
- **Falls, hurts and drowning** ([#510](https://github.com/VOTV-MP/Multivoid/pull/510)): nobody else heard them. Kept: the six sounds, placed at the player. Done otherwise: the one table.
- **A player on a chair** ([#552](https://github.com/VOTV-MP/Multivoid/pull/552)): the body stood in the seat, and two players could take one. Kept: the host files who sits where, the others
  hang the body on their own copy, and a taken, held or far seat is refused. Added: the newest of several quick sits is the one judged,
  a refusal names the taken seat, and a host whose last guest leaves keeps its own.
- **A new name in a session** ([#500](https://github.com/VOTV-MP/Multivoid/pull/500)): it waited for the next join. Kept: the ask, the host's check, its pace and the line that tells everyone.
  Added: a muted player's new name waits for the end of the mute.
- **The Krampus** ([#525](https://github.com/VOTV-MP/Multivoid/pull/525)): he shows to the player he hunts alone, and a guest's copy knew no such player. Kept as written, with its drill step.
- **The body a saucer drops** ([#534](https://github.com/VOTV-MP/Multivoid/pull/534)): it fell on the host's screen alone. Kept as written. Changed: its drill fails on an event, not on a clock.
- **A kerfur skin's face and glow** ([#539](https://github.com/VOTV-MP/Multivoid/pull/539)): the apply read a class still loading and failed for good. Kept: the finding, and that it waits.
  Changed: nothing is written before the class is there, so the body is never half dressed.
- **The Gray and the scout ball** ([#544](https://github.com/VOTV-MP/Multivoid/pull/544)): a guest's copies hung wrong and made no sound. Kept as written, with their drill.
- **Creatures at rest and far off** ([#543](https://github.com/VOTV-MP/Multivoid/pull/543), [#542](https://github.com/VOTV-MP/Multivoid/pull/542)): a standing creature no longer sends its place on every tick, and a far copy is
  moved every 2nd or 4th frame. Kept: both rules. Added: the distance is the view's, zoom included, and a crowd past 31 is read in fair turns.
- **A run that ends by closing the game** ([#524](https://github.com/VOTV-MP/Multivoid/pull/524), [#504](https://github.com/VOTV-MP/Multivoid/pull/504)). Kept: in a session a
  creature's catch is a revive, the super physgun stays a Sandbox item and a line says why, and both drills' steps. Changed: one table for both, a host alone keeps the game's own end, and the
  creature that clears the screen is stopped before it does.
- **The Thunder Wisp's zap** ([#475](https://github.com/VOTV-MP/Multivoid/pull/475)): only the host's Wisp zaps, and a guest saw no beam and heard no thunder. Kept: the host sends each beam, and a guest's own draws without harm.
  Changed: the zap's class is looked up again in each world, and the drill counts the host's beams in both arms.
- **The shrimp ritual** ([#522](https://github.com/VOTV-MP/Multivoid/pull/522)): it ran on every machine for that machine's own player. Kept: the host's ritual answers the player nearest to it, and a guest's own no longer runs.
  Added: a dead host beside the shrimp does not take it from a living guest.
- **Wolfgang, the cave centipede** ([#569](https://github.com/VOTV-MP/Multivoid/pull/569)): each machine had its own. Kept: the host's stands on every screen with its young, its body pulled along by each guest's copy. Changed: its drill fails on events, not on a clock.
- **The Firetank** ([#547](https://github.com/VOTV-MP/Multivoid/pull/547)): the Grays' box, the Firetank out of it and its flame were the host's alone. Kept: a guest sees all three, burns when the flame finds them, and has a saved Firetank once. Changed: a big gas can's
  flame is no longer taken for the Firetank's, and the drill's guest walks to it.
- **A crushed roach's husk** ([#513](https://github.com/VOTV-MP/Multivoid/pull/513)): a guest's crush left a husk that guest alone had. Kept: the guest's ask says the roach was crushed, and the host makes the one husk everyone gets. Changed: a malformed ask is said in the log, and the
  drill wants exactly one husk.
- **The Arirals' shrimp** ([#229](https://github.com/VOTV-MP/Multivoid/pull/229)): every machine's Arirals ate against its own player. Kept: a guest's are refused, and the host's leave a shrimp that a guest is near or looks at. Changed: the host asks at the eat itself, at each of its
  attempts, where the first form read every shrimp twice a second; a guest who has turned away keeps it no longer.
- **The Arirals' reputation** ([#521](https://github.com/VOTV-MP/Multivoid/pull/521)): every machine moved its own copy. Kept: the host's number is everybody's, a joiner's
  too, and a guest's swing beside a following Ariral counts. Done otherwise: the guest asks and the host finds who hears it. Left out: a
  guest's wake, whose feed the host cannot see.
- **The horde's saucer** ([#553](https://github.com/VOTV-MP/Multivoid/pull/553)): it healed and spoke to the host alone. Kept: the host's saucer is everybody's, and each player's copy
  helps that player. Added: a guest who comes back is helped too, and a saucer the save brought is told to every guest.
- **The madness combat event** ([#572](https://github.com/VOTV-MP/Multivoid/pull/572)): guns, count, track and grunts were made around the host. Kept: the host runs it, every guest
  gets five guns, and grunts come at each group of players. Added: one set of guns for a player in an event, one bonus grunt for a fourth
  kill, nobody dead or on a visited map served, and a guest's shots with the event's guns count.
- **A guest carries the living Erie** ([#514](https://github.com/VOTV-MP/Multivoid/pull/514)): a guest's pick-up was refused with a line. Kept: the host runs the Erie's
  own drag on the guest's body, and the guest lets it go or throws it. Changed: the press that throws uses nothing in the
  guest's hand, a hold ends on both sides when a message could not be sent, and a guest who leaves with it lets it fall.
- **A goose plush's Rufus** ([#594](https://github.com/VOTV-MP/Multivoid/pull/594)): a plush a guest broke loosed them on that guest alone. Kept: one set, the host's, each
  going for the nearest player. Added: they face where they run, and the hold makes a guest bleed.
- **The Furfur** ([#558](https://github.com/VOTV-MP/Multivoid/pull/558), [#408](https://github.com/VOTV-MP/Multivoid/pull/408)): each player's game stood its own somewhere else. Kept: the
  host picks one player for each Furfur, a wend skull's ten go to whoever burned it, and the natural one picks anew each
  time it hides. Done otherwise: every player sees it, and it fades by the sight of the one it haunts, whom the host's own
  game asks for it, so a guest sends no sighting. Added: the nightmare for that player alone, and one toilet Furfur for all.
