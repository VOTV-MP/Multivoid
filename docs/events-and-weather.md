# Events and weather

## Purpose

The shared world's own progression: the clock and the sky, the weather, the ambient spawners
and who is allowed to roll them, the story and scheduled events and how a client sees one fire,
the actors an event flies in, the walking pyramid, the base alarm, the emails and the daily
task. The rule under all of it: shared-world randomness is rolled once, on the host, and a
client never rolls a shared outcome.

## How it works

### The clock and the sky

The game's clock lives on one actor, the day-night cycle, and the sun is a pure function of it. The
host streams its clock -- the within-day time, the absolute time and the day number. On a client,
right before each tick of its world's cycle (the menu scene's own cycle is left alone), the lane
holds the cycle's rate at zero and writes the host's last sample in, a newly arrived one or else
the last one again, so the client's clock advances only with the host's and neither its own advance
nor a write on the client (its cheat menu's day buttons, which do nothing there) reaches a
midnight: the midnight's shared outputs (the dish hash codes, the daily task, the Bad Sun roll, the
results mail) are the host's, and the host's midnight reaches a client as one sample carrying the
next day number `[V]` (`coop/world/time_sync`). At that sample a client performs its own share of
the rollover, the part each machine keeps for its own player: its profile's days lived, its count
of midnights since its world loaded (the insomniac achievement at seven), the day's music flags set
again, and game mode 0's day-number achievements `[RD]` (`coop/world/day_edge`). Its hour pulses
still run, so the game's automatic 6 am drone order is latched on a client: its slot can load the
flag open from the save, and the midnight that re-opens it daily is the host's alone; the weather
births and the event walk are held too (below), and the sky eye is the host's (a client's own noon
roll is refused) `[V]`, and so are the jellyfish (a client's own 18:00 spawn is refused) `[V]` and
the red sky (a client's own toggle is refused, its start and its end alike: `[V]` on a reflected
call, the noon's own route `[RD]` by the gate's every-route design), and the flesh rain (a client's own is refused, `EventCue` 163 plays the host's intro on each client, and one beyond 150 m of every rain gets a rain begun on the host about its puppet: `coop/world/flesh_rain_sync`, drill `coop/dev/flesh_rain_drill`) `[V]`,
and so are the Christmas tree's gifts (below) `[?]`. Game mode 5 resets the time
of day every second on every machine; a client refuses its own copy of that loop at the loop's
once-a-second resume, after the one pass its begin-play runs, which the clock takes back `[V]`, and
the mode's other flows run on: its needs restore `[V]`, its ambience and spawners `[RD]` (measured
on a master spawned in a joined world; one a mode-5 world loads with is `[RD]`). A sample is sent
each time the host's clock has moved half a game minute, and at least twice a second: every 500 ms
at the normal speed, where a game minute holds about six, so a client's own minute and hour pulses,
its sun, sounds, decals and weekday, follow the host's minute for minute `[RD]`; in the shared
sleep (on [players.md](players.md)) one comes about every 80 ms `[RD]`, and a frame longer than
that on either peer can merge two and skip a minute's pulse `[RD]` -- one night gave 44 of 45
`[V]`. The star dome's random orientation, the save-derived moon phase and the sky eye stream from
the host once a second (`coop/world/sky_sync`) `[V]`. So does the earth teleport's black hole: the event's `tp` hides the
day sky and shows the black hole 20 s in and turns them back 86 s later, unless a game rule keeps the black hole. A
client refuses its own `tp`, takes the host's flip through the sky's own `skyVisibility` and the black hole's light,
and reads the emails from the host's feed; its two 2D sounds are carried as EventCue ids 100 and 101 (`coop/world/world_sound_sync`). A joiner gets the flip with the sky
(`harness/autotest/autotest_sky_tp.cpp`, `sky_tp_drill`) `[?]`: the client's sky flips and turns back with the host's, and a
client that joins mid-flip gets the black hole at its join (the drill's first rig run is pending).

### Weather

One actor owns the weather: its scheduler timers for rain, fog, super fog and permanent rain,
a dozen state fields, and the mutator functions everything else calls. On the host, observers on
the four scheduler functions read the state after each fires, dedupe it by hash and broadcast it
on change and at a joiner's connect (`coop/world/weather_sync`). On a client the same four
scheduler bodies are cancelled before they run, so the client never rolls "rain now", and a
received state is applied through the mutator functions rather than field writes, because the
snow function alone has dozens of Blueprint listeners (`coop/world/weather_rain`). The actor's
lightning timer only flashes the sky and nothing in the game starts it `[RD]`, so no lane takes it.

A lightning strike is a transient actor that the world's sources bear from their own Blueprint
graphs, so the script-body gate watches the strike's own begin play on both roles
(`coop/world/weather_lightning`). The host sends where its begin play put it. On a client every
strike, the host's copy or one the client's own game bore, begins with the game's two switches for
a strike's damage and blast written (`ue_wrap/world/lightning_strike`), so it is bolt, light,
sound and flash only; the client takes the blast once, from the host's explosion `[?]`. A guest's lightning rod names the camera it was used from, and the host runs the rod's line itself and bears the strike where it lands (`coop/world/rod_strike`) `[?]` (the rod drill has not run against this). The outside
church's roll that throws a storm's strikes is the host's too, and it is thrown around one player
picked per roll, so the rate stays one world's (`coop/world/storm_target`); a client's own roll is
refused `[?]`. A player in a visited map (the backrooms) is not picked, and with no player in the
world the roll is refused, as the game's own trip leaves the church behind `[?]`.

Fog is not a flag: the enable flags are config gates, and the active fog is an actor (the rolling
fog controller, the super fog) that ramps the height-fog density over its own duration and
destroys itself; the host mirrors the actor's life (`coop/world/weather_fog`). The red sky is a
story event actor that the clock's hour pulse toggles at noon on every peer -- a living one ends,
else a one-percent roll starts one -- dispatched inside the Blueprint, where the script-body gate still sees the toggle: the host sends
its red sky as each toggle leaves it, and a client refuses its own and runs the host's through
the same toggle (`coop/world/weather_redsky`). The Bad Sun is a story event actor too, but every
peer runs its own copy by the shared clock and the harm is local: its widget traces from the local
camera and hurts the local player. The host owns whether a copy exists -- it sends its state as
`Spawn Bad Sun` returns and as its copy's own `remove()` returns (the midnight roll stays the host's,
and now crosses). A client's own `Spawn Bad Sun` is refused at the script-body gate, and a client
keeps exactly one copy: the host's present spawns one if none lives, and the host's absent destroys
an inactive copy at once and leaves an active one to fade by its own clock
(`coop/world/weather_badsun`). The clock half is `[V]` (a client's own copy activates at 07:00); the
wire half is `[V]` (the lane's drill: a spawn, a refused client spawn, the end, a rejoin and a joiner's
stale copy, each with its red), the day cycle's midnight route `[V]`, and the cheat menu's `[RD]` (its
handler needs a Sandbox or flying world). The black fog and the rolling fog the clock rolls
funnel through the engine's finish-spawning call, where a client-side catch destroys any birth
the host did not command (`coop/world/weather_event_births`). The black fog's whole show plays round the local
camera and runs on its own clock for about three minutes, so the host's weather state carries whether one lives: a
client spawns its own copy at the host's start, or at a join while it runs, and runs it out through its own fade at the host's end (a destroy from outside leaves the ambience muted and plays the end's thump, `[RD]` the blackFog blueprint); the
eyes its timer spawns are made by the host's fog alone, and every client sees them as copies (`coop/creatures/owner_entity_sync`); a client's own fog makes none (`coop/world/weather_fog`) `[RD]` (the drill
`coop/dev/blackfog_probe`). The rolling fog's density follows a noise its
controller seeds at random on each peer; the host's state carries its time, pace and duration too, which a client writes on
its copy (Ghezra/Multivoid issue 55). The actor rolls that time 0.2 s after it is made, so the host announces its fog only after the script gate has seen the roll, and a client's mirror, which rolls its own at the same delay, gets the host's time written back at once (`coop/world/weather_fog`).

Fireflies are the one peer-symmetric weather: the spawner rolls a ring around the local camera,
so every peer keeps its own and shares each spawn, and the union is fireflies near everyone
(`coop/world/firefly_sync`).

### Holidays

The game decides its four holiday flags (`isHalloween`, `isChristmas`, `isEaster`, `april1st`) once per level load from the
machine's own date, in the gamemode's `setJolly`, and each ATV writes an `april1st` of its own at its begin play. A joiner
whose clock says another day would load the host's save into another holiday: a witch broom that ends itself, a tree that is
not there, a winter that is not. The host's server row `world.holidays` (`auto`, `none`, or a comma-separated set of halloween,
christmas, easter and april1st, in any case; `/set world.holidays <set>`, and no other text is taken) is the choice, and only a
person writes it. What the host's world came to from it is a second row, `world.holidays_today`, which the mod alone writes
and every client takes: on its session's first tick the host resolves `auto` from the four flags its own world loaded with, an
explicit set is written into the host's gamemode, and a `/set world.holidays auto` mid-session runs the game's own date logic
again. A client's `setJolly` is cancelled in a gameplay world and writes the held set instead, before the objects the save
loads, and each of its ATVs takes the set's `april1st` at its begin play (`coop/world/holiday_sync`). What the host's world
decided at its own load keeps the date-based flags, since the game decides holidays once per load and the host's load comes
before its session. A client that holds no `world.holidays_today` when its world loads, or a text that names no holiday, runs
the game's own date logic and says so once. `[?]` the rig's drill (`coop/dev/holiday_drill`: join, broom, atv) has not run on this build.

### Who rolls

A connected client ticks no shared-world spawner and rolls no shared-world spawn (`coop/world/spawn_authority`), by one
table of the bodies a client must not run, a spawner's tick or its entry function, each refused at the script gate by a
watch on its class and function names while a client session runs. Shared-world content then arrives only from the host
through the character, world-actor and prop mirrors. A spawner anchored to the player's camera (the sus hole, the
pinecone drops) is the exception: each peer rolls its own, a guest's game refuses the birth and sends the product and
place, and the host makes the thing, which reaches everyone as any host birth does (`coop/world/spawner_roll_intent`).
`[V]` on the rig (the drill `spawner_roll`). The level's own rolls that make or end what everyone shares are the host's too, rows of the same table: the two rune places
(a rock that enters their box becomes a rune, whoever threw it), the two arg places (twelve shrimps under water at a blast,
and a ring of six objects), the Christmas tree's gifts and boots, the sugarcane grower and the mound the altar puts at 3 am.
What the host's roll makes or ends crosses on the lane of its kind (props, container contents, plants, mounds) `[?]` (not
yet run on a guest).
The prop that flies at a player (the level's spooker, every 5 to 30 s) is the host's too, one roll thrown around one player
it picks as a lightning roll's is, and the prop it pushes is streamed to everyone (`coop/world/spooker_sync`); a push at a
prop the picked guest looks toward is not applied (`coop/player/guest_view`) `[?]`.
The green fire (the level's spawner, in the hour after midnight from the seventh day) is one fire for everyone: the host's, mirrored
as a world actor, with the touches it has left sent to every client (`coop/world/greenfire_sync`). A client's spray is the
host's ray of it, so the copy refuses the client's own touch; at the last touch the copy plays its own ending, and what that
ending would bear is refused (`coop/world/shared_births`). The fire's pull at a player's eyes stays each player's own `[?]`.
The remaining randomness is closed shape by shape: a mirror where the host
owns the roll and the state, an intent where a client's action makes the host roll (a shop delivery time, a signal
catch, a device claim), and a shared seed where the game already uses a seeded stream. Cosmetic-local randomness (view
bob, flicker, exhaust) is left alone. The lockers are such a mirror: a client's own `ticker_lockerhead` (hourly: a head
in one at 8%, a corpse at 1%) is refused, and the host sends what its dice left, and a head spent, by the locker's place as its own calls run
(`EventCue` 193 to 197, `coop/world/locker_contents_sync`); a joiner's list is read from the world, and a corpse's
remains and stain cross on their own lanes. Known limit: a guest who opened and closed a locker before its head's word
arrived keeps the head until it opens it again `[?]`.

The gamemode's night roll is the host's. It is a one-shot timer, re-armed every two to five minutes, that in a
night from the fourth day rolls a three-percent chance of a visitor: a Geom Octa four times in ten, else a night
egg. A client's body of it is refused at the script gate, which also ends its own re-arm, so a client never mints
either; the host's roll is a spawn source of the character lane, and the Octa or the egg reaches every client as
a mirror `[V]` (`octa_drill` births). The Octa's attack on a player is relayed from the host (`docs/npcs-and-kerfur.md`).

### Story and scheduled events

The scheduler is the save's own time step: it walks the event table and runs each due row
through the eventer, all inside Blueprints. The host sees each fire at the verbs: script-body
watches on the eventer's `runEvent` and `runSpecialEvent` broadcast every call whose body completed --
a scheduled row's, a dev-menu fire's, the game's own menus', and, for the prank roll, the case
`summonArirPrank` actually picked, one broadcast per occurrence (`coop/world/event_fire_sync`).
The client keeps its own copy of the walkable event list empty, a one-integer write held right
before each tick of the clock's cycle, which the game rebuilds unconditionally at every world
load, so its scheduler fires nothing as the host's clock moves it. What a client does with a
received fire is a per-row policy kept in the code: rows whose outputs already ride a lane
(props, creatures, the ATV, sleep, the wisps, the cues, the devices) are not replayed, because
replaying them would deliver the effect twice; the level flips, story flags and cosmetic sounds
no lane carries are replayed through the same native verb. A prank's rolled case arrives as its
own `runSpecialEvent` fire and meets the same policy: a graffiti decal, a scare box's arm or the
alien sounds' noisers (each player's own, around them) are replayed, the outcome the host rolled;
a case whose output rides a lane or stays on the host is not. A client runs no eventer verb of its own: the game's event and cheat menus are refused there,
and the one eventer call it runs is the replay's own. A replay is skipped when the client's own
passed list already carries the row, unless the host says the event is in flight; one whose world
or eventer is not up yet waits and is retried each second. A special fired before a peer joins is
not replayed to it: a scare box armed earlier stays unarmed on the joiner, and a decal it spawned
reaches the joiner only if a lane carries it. The Tools window's Events tab runs an event through the same host path, so a
forced event broadcasts like a scheduled one. It refuses running clients, including a join in
progress, and a queued trigger is bound to the submitting session's start serial and world
generation, so restarting the same session object cannot carry an old request into the next run.

The game keeps a registry of in-flight events: a reference count and the live event actors,
maintained by the actors themselves. The host sees each event begin and end at `lib_C::setEvent`
(a script-body watch) and, at a joiner's ready edge, reads the game's own registry and sends one
snapshot entry per in-flight event so the joiner replays it from the start with the in-flight
override (`coop/world/event_active_sync`). A creature with no event row is not replayed: the host sends the
creature's count of running events whole, by element id, and a client applies it to its mirror's
registration in the event count (`coop/world/creature_event_relay`) [?]; the creatures whose event
is computed from the local camera, render state or player 0 (the killer wisp, the fossilhound, the antibreather, the egg) keep their own per viewer. Events whose only trace is a one-shot particle emitter
(the meteor shower) are mirrored as cues: the host sees the row's `runEvent` return and broadcasts
the emitter's identity and position, a joiner's snapshot reads the live emitters from the object
index, and a client spawns the same emitter (`coop/world/event_cue_sync`). A cue no row announces is taken
at its emitter's birth: the host sees the particle component born, reads its template at the next tick and
sends the component's own place (the growth area's glow at the plant it fertilizes) `[?]`.

An event whose actor stands on the host alone never registers on a client, and the game's `activeEvents` count is what
its threat music, the meta paranoia, plays on: while any event is registered, `mainGamemode.threatMusic` fades the threat
ambience in. The host tells every client when the first of its live registrations of such a class begins and when the
last ends (`EventCue` 104, `x` 1 or 0), and a joiner while one runs; a client registers one stand-in event, its eventer
(which never registers itself), through the game's own `setEvent`, and ends it (`coop/world/host_event_presence`). The
classes are listed there as each is measured: the vent knocker (`kocker_C`, day 12) so far, whose knocks a client's
player in its box (a metre cube in front of the main computer) starts on the host. `[V]` on the fork's build of the same
change: slot 1 counted one event more from the knocker's spawn to the host's end; before, none.

An event actor's sounds and shakes run in its own script, on the host. `coop/world/event_show_sync` holds a row for each:
the fossil boar war's two far sounds and camera shake (`EventCue` 192) and the hill roller's rumble, at its place (193).
The jumping alien cutout (`alienJump_C`) crosses on the world-actor lane and its copy runs neither its begin play nor its
box; the host says when it stands up (194) and when it has thrown (195), and a joiner is told of one that is up. On the
host it, and the lantern prank's radar blips (`fakeRadarWalker_C`, the same lane), read the player nearest them. The salt
pile (`saltpile_C`) crosses there too, and a guest's save load bears none. The angry church's anger and harvests, with the
scream a harvest plays, are the host's (`coop/world/church_state_sync`, 196), a joiner is told them at its ready edge, and
a guest's church does not strike by itself. Drill `coop/dev/story_drill` `[?]`.

The level's Ariral ship outside the signal lab (`arirShipAppear_C`) is raised by its box on the host: the host sends its
coming (`EventCue` 197), and to a joiner while it is up, and a guest's ship runs its own `appear`. Each copy goes when its
own player has looked at it, or by daylight; a guest's fade adds no mails, and a guest's copy of the box is refused. The
fighter's flyby (`arirShip_C`) crosses on the world-actor lane with its tick given back. The rock at the Antibreather's
cave is the host's (198): its spawner reads the player nearest it, a guest's `block` is refused once the host's word has
come, and a "shut" waits while that guest stands in the cave's mouth (`coop/world/cave_rock_sync`). The Halloween
pumpkins are the host's one set, minted by its level load and crossing on the world-actor lane; a guest's own are refused,
and a guest's take runs on the host (`coop/props/prop_act_halloween`). The count goes to every player (199): said after
`addPumpkin`, so each guest's own game hints and laughs, quiet after a spooky pumpkin's `check` and to a joiner. The
horde of the thirteenth is the host's. Drill `coop/dev/story_two_drill` `[?]`.

### The sleep events

Three of the eventer's events wait for a sleeper: the bed event (`bedEvent_C`) moves the slept-in bed and its sleeper on the
next wake, the treehouse sleep (`event_arirTreehouseSleep_C`) sends the next waker to the treehouse's pillow, and a dreamer
(`dreamer_C` and its child) waits in the gamemode's `dreamers` until a nightmare dreams it. Each stands on the host alone: a
client's game bears none of them, its save's own included (`coop/world/shared_births`). The first player to take one has it
(`coop/world/sleep_events`): a client that wakes from its rest alive is ordered to the event's place, the bed of its rest's
class within 4 m of it moves there and is streamed until it rests, and the event ends. A death or a leave asleep is no wake,
and a client seated or in a visited map is passed over; the event waits on. The bed the host's own wake moved is streamed too.
Every client is told the host's first dreamer (`DreamerState`) after each one's begin or end. A client's nightmare dreams
it and claims it (`DreamerClaim`); the host judges the sender's life and rest, the dream and its day, and ends its dreamer.

### The actors an event flies in

The saucers, the mothership, the jellyfish and their kin are not characters, so the character lane
cannot drive them. They have their own mirror (`coop/world/world_actor_sync`): a name-matched class
list disjoint from the character one, a full-rotation pose batch, a spawn that carries scale and a
class-interpreted birth blob (a coin is born with the points its material comes from), a destroy
broadcast, and a dead-retire in the host's pose walk for the actors that destroy themselves at an
event's end. Their births follow the creatures' rule (`coop/world/shared_births`): the host's are
enrolled whoever bore them, caught at the native function seam, and a guest's game is refused its
own, but for the few that are one player's (its shot, cigarette, bee box, bottle, nest and toilet)
`[?]`. A mirror stops whatever its class simulates with (the coin's sphere, the jellyfish's
capsule), so the pose drive alone moves it `[V]`. A heading that lives outside the actor's rotation
streams as an auxiliary yaw.

The walking pyramid rides those rails for its spawn, pose and despawn, the creature lane for
its four wisps, and the event lane for its identity; its own lane owns the one axis nothing
generic carries, the brain: its four brain bodies are refused on a client at the script gate, the
gather choreography is relayed, and the wisp it chases is streamed by identity so the mirror
runs the native chase look (`coop/creatures/piramid_sync`).

The vent crawler (day 5) is a character, so the creature lane mirrors it and refuses its BeginPlay and box overlap
on a client. The crawl is the host's: the first body in the crawler's box, the host's player or a client's puppet,
starts it, and the crawl's pose, the signal room and balcony doors' moves and the balcony door's keypads reach a
client on their own lanes. What the crawler's graph plays itself does not, and it has no lane of its own: the two
vent steps, the steps along the crawl, the metal break and its burst, the hanging vent's swing to where it stays
frozen, and the signal room door's power, written as a field. The host watches the box overlap, whose first call is
the one the graph acts on, and sends one EventCue (id 102); the client plays all of it on the crawl's own schedule,
the timeline's events at the times and with the volume and pitch its own tracks give, read from the mirror's
timeline, and the swing through the engine's own transform math, so the vent stops where the host's does
(`coop/world/vent_crawler_sync`) `[V]` (`harness/autotest/autotest_vent_crawler.cpp`: a client a minute past its join
starts the crawl with its own player; its door closes and loses its power, 23 sounds and the burst play, and the
doors, keypads and vent end as the host's).

The lantern prank (day 15, `arirBuster`) leaves two crates and a notepad (`prop_notebook_busterSpawner_C`) at the
buildings by the Hole; they are props, and cross as any prop. Any use of the notepad swaps it for a plain notebook and
sends an Ariral at the door (`arirSlapper_C`, a follower child). A client's use ran on its own copy: the notepad went
for everyone through the destroy seam, and the Ariral stood on that client alone. A client's use is now asked of the
host, which runs it on its own copy as it converts a raw patty (`coop/props/prop_act_host`), and the Ariral the host's
notepad mints is caught at its spawn and mirrored (`coop/creatures/npc_world_enum`). `[V]` on the fork's build of the
same change: slot 1's use was granted and converted on the host, and the Ariral stood on all three peers; before, on
slot 1 alone, with the notepad gone everywhere.
The picnic's two Ariral warp arrows (day 8, `arirShipVanishing_C`) are not world actors either: the picnic is a
`trigger_spawnProp_C`, which spawns its prop row's class, and an arrow is a saved actor that stands where it is put and
fades for whoever comes near. It ran on the host alone, so a client saw only arrows its save already held, and kept them
after the host's picnic was cleared. An arrow now crosses by its place on the fixture lane, as a dirt hole does, and its
end crosses with it: a client binds a loaded arrow that stands where the host's does, spawns a copy only when none is, and
the joiner's census-end ends the loaded arrows nothing named (`coop/world/ambient_fixture_sync`). Each copy fades for its
own player. `[RD]` on the fork's build of the same change: the host's picnic took every peer from 0 arrows to 2, a joiner
after it had the same 2, and the clearing took all three to 0; before, a client saw none of the picnic's.

The garage Soltomia (day 34, `soltomiaCleaning_C`) is spawned in the garage by its event on the host alone, hidden; its
begin play cleans the ATV. A player in its box shows it, pulls the ATV into the garage, shuts the garage door and unjams
the base's doors; the door opened, it plays its montage, whose throw hides the sponge it holds (`StaticMesh`) and throws a
`prop_sponge_solto_C`, and it ends at the montage's end. The ATV, the doors and the sponge reach a client through their
own lanes; the Soltomia did not, so a client saw its ATV move and a sponge appear from nothing. The host sends its box's
run once per Soltomia (`EventCue` 111 its yaw, then 110 its place; the box's hook runs on every overlap, so the host
holds the Soltomia it sent), each `opened` while it is active (112, the door fires it once per opening), and its end
(131). A client spawns a copy there, its begin play, box and end refused, and shows it as the box's run does (its mesh,
squeak, dust and talk); at 112 the copy plays the montage, and the sponge its throw makes is ended at its birth, since the
host's crosses; at 131 the copy is destroyed if its own montage has not ended it (`coop/world/soltomia_sync`). A second
show for a copy that is live moves nothing, a place or yaw that is not finite spawns nothing, and a copy is destroyed
when its session ends.

A joiner is answered at its ready edge from the host's Soltomia as it stands, read fresh: none, or not yet shown, sends
nothing (the box's run will); shown with no montage playing sends 111 and 110; shown and the montage playing with the
sponge still held sends 111, 110 and 112, so the copy plays the montage from its start; the sponge thrown sends nothing
(the creature's last seconds are not shown to a joiner, and the host's sponge crosses on the prop lane). The host logs
the row it chose: `soltomia: joiner slot <n> -- row <1-4> (<state>), sent <cues>`. Known limits: the cue carries no id,
so one Soltomia is mirrored (the first active one; a second is named once in the log), a joiner whose ready edge falls in
the 0.5 s between the door's `opened` and the montage's creation reads row 2 and its copy stands still until 131, and rows
3 and 4 are proven by the code and that log line alone, since a rejoin outlasts the montage on the rig. `[V]` on the fork's build of the
first change: before, the host's Soltomia showed and threw and slot 1 had none; after, slot 1's copy showed at the host's
place and yaw, played the throw, its own sponge was ended, and it ended with the host's one sponge. The drill is
`soltomia_drill=show|join|end` (`coop/dev/soltomia_drill`; reds `soltomia_send_off`, `soltomia_join_off`,
`soltomia_end_off`).
The ship beside the radio tower's top from day 20 is an event actor of its own: `arirShip_tower_C` is placed there,
and its begin play loops every 5 s. A shown ship fades out (its fade's end leaves a `ufoDreamer_C` and ends it), and a
hidden one fades in on a 10% roll from 21:00 to 03:00 while player 0 stands in its box and has not just seen it; a radial
force then pushes the props near it. Every peer rolled it for its own player, so a client's ship showed on that client
alone and pushed its own copies of the props. The ship is the host's (`coop/world/arir_tower_ship_sync`): the host sends
its `appear` as it changes the ship (`EventCue` 106), and to a joiner while it is up, and every 5 s it rolls the game's
own odds for each client's player in the box who is not looking at it; a client's own `appear` is refused, and the
host's runs on its copy. `[V]` on the fork's build of the same change: with slot 1's player in the box, the host's roll
showed the ship on all three peers and took it away from all three, and slot 1's own `appear` was refused; before,
slot 1's own showed on slot 1 alone.

The warning obelisk (day 25, `obelisk_C`) is spawned by its event on the host alone. Its begin play drops it from high
above; its landing shakes every camera near it, fires its particles, flags its radar point (the base alarm), pushes the
props round it, flings seventy rocks, leaves the standing `prop_obelisk_C`, punches the main player and hides its own
mesh. The rocks and the standing obelisk are host births and crossed as props, so a client saw them appear with no fall,
shake or punch. The host now sends the obelisk's begin play while it has not fallen (`EventCue` 108 its yaw, then 107
its place), and a client spawns its own copy there, turned as the host's, so the fall and landing play for its own
player as the game's do: its own camera, its own punch, its own event count. The copy's push is turned off, as the
host's push moves the props, and the props the copy's landing makes are ended at their birth, as the host's cross
(`coop/world/obelisk_sync`). A joiner loads the obelisk the save holds. `[V]` on the fork's build of the same change:
slot 1's copy fell from 10 km to the ground at the host's yaw, its landing's 71 props were ended, and every peer held
the host's 136 rocks and one standing obelisk; before, slot 1 had no obelisk.

A story event's trigger box (`trigger_box_N_C`) runs its targets when a player of its class list walks in, and the
host's copy sees a client's puppet, a `mainPlayer_C`, as it sees its own player: a client standing in the obelisk's box
ran the host's box and the obelisk fell on every peer (measured on the fork's build). A box whose row is replayed on
clients is armed there too, and the dropped Ariral gun's (day 24, `TB_event_arirToe`) then ran on the client's copy as
well, leaving that client a gun of its own beside the host's. A client's own copy of a box listed in
`coop/world/event_box_authority` is refused, so only the host's runs. `[V]` on the fork's build of the same change:
slot 1's walk-in into its own garage box left it a gun nobody else had; after, its box was refused and it had none.

The teleport chamber's trigger (`trigger_tpChamberSpawn_C`) also runs on every machine that sees the walk-in: 43 s on it
makes the chamber, which makes its gravity gun, shakes and flashes the screen and cuts the power. Each client's run left it
a chamber and a gun of its own beside the host's. A client's run keeps its show and only its chamber's spawn is refused
(`event_box_authority`; drill `chamber_drill`, red `chamber_refuse_off`). `[V]`

The sixth week's flyovers, the peeping UFO (`morningUfo_C`), the Rozital mothership (`rozitBorg_C`) and the drop
saucers (`ufoDropper_body_C`, `ufoDropper_car_C`, `ufoDropper_tank_C`, `ufoDropper_pig_C`), are spawned by the
dispatcher on the host alone, and reached no client. They are now among its mirrored outputs, and
`coop/world/flyover_sync` carries what the actor pose does not.
The mothership's copy runs its own tick, which flies its ships, and takes the host's `alpha` every 2 s (`EventCue` 115).
The UFO's box is refused on a client, and the host sends its show (113); the UFO's look at player 0 is served the
nearest player, so a client's player can scare it off. A saucer copy's begin play, box, deploy, drop and end are refused;
at the host's deploy (114) it shows and plays its timeline, which lowers it and blinks this machine's lights, and the
car, body, boar or Firetank's box it drops is the host's (the boar, `grayboar_C`, a prop of the prop lane; the box,
`firetankDeploy_C`, a listed world actor), the falling body (`fallingBody_C`) as a listed world actor whose copy the
host's pose moves and whose landing a guest does not hear (`falling_body_drill`, red `falling_body_off`). A client ends a saucer it loaded from its save where the host's copy
stands or the host has none (116: the host's saucers, sent to a joiner at its world-ready, then an end marker).
A joiner is told of a saucer already lowering behind its copy, whose timeline starts there `[?]`.
`[V]` on the fork's build of the same change: before, slot 1 had none of the four;
with the lane off, its mothership stood at alpha 0 and its saucers never showed; after, its mothership tracked the host's
alpha, its UFO showed and flew, its saucers showed and blinked its lights, and the host's car reached it.

The Cookier (`cookier_C`, the eventer's `cookier` row) stands placed in the map and walks a path once, dropping
cookies. The game hides the whole actor and never shows it, so nobody sees it walk, in single player either. The eventer runs
on the host alone, so a client had the cookies without the steps. The host's Cookier is on the world-actor lane while it
walks (`coop/world/cookier_sync`): a client's copy, a joiner's too, goes the host's path with its steps, and ends with the walk. The save keeps a walk in progress and its load runs it on, so a mid-walk joiner's own
Cookier walked too, its cookies its own; a client's own run is refused. `[V]` (`coop/dev/cookier_drill`; red `cookier_red=walk`: no Cookier on a client).

### The story's scenes

The basement fridge, the centre chair's skeleton, the skull ritual, the blood skeleton, the steppers and the Rozital ship:
[story-scenes.md](story-scenes.md).

### The ambient UFOs

The gamemode arms five timers at begin play, each rolling and re-arming itself: the ball (high over player 0's
camera, every 40 to 75 minutes), the boo (somewhere over the map at night from day 21, as often), the pill (over the
lake glow at night from day 7, every 90 to 112 minutes), Joel (over the radio tower by day from day 14 while a player
stands at its top, checked every 5 to 10 minutes) and Midas (the level's own UFO, at night from day 14, every 100 to
120 minutes); the last three come once a session. They are the host's, and every player sees the same ones. A client refuses all five timers (`coop/world/spawn_authority`). The host's four minted UFOs are
on the world-actor lane, so each client gets a copy, which runs the UFO's own
animation. The ball and the boo roll their path on each machine at birth: the ball the turn and the two ends its
lights fly between, kept from its construction script because the engine refuses to move those parts afterwards,
and the boo the wobble of each point of its flight spline. So the host sends what its copy rolled (`UfoEvent`),
right after the spawn it follows on the same ordered lane (a joiner gets each UFO still flying, enrolled again if the last client's leave drained it, and its path at its ready
edge), and the client writes it over its own before the copy flies; a path the receive boundary refuses is logged with
the UFO's id, and that copy flies its own roll (a boo) or stays parked (a ball). The host relays the Midas take-off, and each client runs
its own. A copy the host ends first gives back the event entry its script would have given back on its own way out
(`coop/world/ufo_sync`) `[?]` (`harness/autotest/autotest_ufo.cpp`, `ufo_drill`: the host's ball path reaches a client's copy, and a
joiner's at its ready edge; the boo's path sync is `[?]`, the gamemode's boo needing day 21 and a night hour, which the drill cannot set; first rig run pending).

### The stolen radio tower

Every hour the gamemode's `ticker_radiotowerPoof` may (chance 0.005) spawn a `radiotowerPoof_C`. After a delay it checks
each second whether its peer's view has rendered the radio tower lately; once it has not, it hides the tower through
the tower's own `setHidden` and takes the collision of the tower, its ladder and its two segments away, and later, again
unseen, gives them back and goes. It ran on the one machine, so one player saw the tower gone with only its repair box
in the air, and the other saw it stand (VOTV-MP/Multivoid issue 63). The stolen tower is the host's: a client refuses its
own ticker at the script-body gate, the host's radio tower row on the fuse tower lane carries the hidden state
(`kFuseTowerStolen`), and a client whose tower differs makes the event's own calls (`coop/world/fuse_tower_stolen`,
`coop/world/fuse_tower_kind`, `ue_wrap/devices/radio_tower`). A joiner gets the host's rows at its ready edge `[?]` (the
tower drill's `radiostolen` arm: the host fires the event through the game's own spawn and says in the lobby chat when
its tower reads hidden, and at that line the client's tower must read hidden from the row's bit; `radiostolenjoin`: the
host fires it before the client joins, and the joiner's first row must carry the bit; the red of both is
`dev.tower_stolen_send_off` on the host; first rig run pending). The change's first measurement, with a probe since
removed, had the host's tower go for 40 s and the client's stand before it, and the client's go and come back in the
same second as the host's after.
### The base alarm

One trigger actor is the base alarm: the siren, every red beacon, the ceiling flicker, the
basement grate and the in-flight registry. It is lit when the radar sweep hits an important
point (that is how an event lights it) or by the joke food, and stopped only from the radar
panel. The verb is idempotent and invisible, so both peers poll the active flag once a second:
the host broadcasts a transition, and a client that transitions first (its own sweep tripped,
its player pressed stop) sends its transition for the host to canonicalise
(`coop/world/alarm_sync`). The radar terminal's own beeps are per-viewer by design and have no
lane.

### The basement flood

A burst pipe (`burstWaterPipe_C`, placed in the basement) keeps one bit, `damaged`: its `State` turns its spray, sound and
tick on, its tick raises the basement's flood volume (`waterVolume_basementFlooder_C`, whose height between its two ends
is the level its `getLevel`/`setLevel` read and write), and a toolbox's `toolboxFix` mends it. Each copy ran it alone, so
a flood never reached a client and a client's repair never reached the host (Ghezra/Multivoid#40). The host owns both: the
host sends a pipe whose bit changed from the pipe's own `State` call and the level from the volume's own `addWater` and
`setLevel` once it has moved a whole unit. A client refuses three calls outside the lane's own apply: a pipe's `addDamage`
(a client's hit on a pipe is dropped, not forwarded: a burst is the host's) and the volume's `addWater` and `setLevel`
(so its level is only the host's). What still runs there is a burst pipe's `State`, spray, sound and tick (the tick's one
act is the refused `addWater`), the drain's tick and the volume's `updateWaterData`. The client applies the host's pipe
through `State` and the host's level through `setLevel` and `updateWaterData`, and refuses a level outside the volume's
range, 0 to its `height` (`coop/world/flood_sync`).

A client's repair runs on its copy and is asked of the host (`FloodIntent`), which trusts nothing in the ask but the
pipe's name: it mends its pipe only for a sender that is alive, within 400 units of the pipe by the host's own copy of
the sender, holds a toolbox by the hand the sender announced, and finds the pipe burst. An ask so judged and refused is
answered with the pipe's state, and a refusal at the target check leaves the pipe burst; an ask from a slot that is not
world-ready, past four a second per sender, or naming no pipe or another op is dropped with no answer.
The flood drill (`coop/dev/flood_drill`: `rig: VERDICT flood-burst`, `-mend`, `-far`, `-join`, `-mendold`) reads each of
these on the peers' own copies, and its red arms withhold the send, the judge and the joiner's replay `[?]`.

### The Arirals' bomb box

The Arirals' bomb box (`prop_bombbox_C`, a `trigger_eventer` gift) spawns an explosion at its `exp` point on action 4 and
destroys itself. A client's blast was its own world's, which the explosion lane removes there, and no request reached the
host, so the box never exploded (Ghezra/Multivoid issue 64). A client's action 4 on the box is now asked of the host as a
conversion is (`coop/props/prop_act_request`, `prop_act_host`): the host runs the box's own `actionOptionIndex`, its
explosion reaches every peer through the explosion lane, and its destroy removes the box everywhere. The act drill's
convert phase covers it (`prop_act_drill=convert`, `prop_act_convert_rows=bomb box`): the host counts one conversion and one
captured explosion, the client sees the explosion applied and the box gone; with `prop_act_convert_off=1` the row FAILs
with "bomb box: the host processed the commit with no conversion: 0 conversions on the host, 1 expected", and
the whole phase with a rejoin leaves the joiner none of the raw props, the box among them `[V]`.

### Sounds played at a place

The one-shot sounds that cross to the other players have their own page, [world-sounds.md](world-sounds.md).

### Emails and the daily task

Every email producer funnels through one gamemode function into the save's list; the host owns
the append, and a receiver reproduces the whole thing in one reflected call, the row, the ding
at the laptop and the tab highlight, re-stamping the date from the synced clock; a deletion is
mirrored from either side (`coop/world/email_sync`). The daily task is host-authored, because
every live writer of it runs only on the host: the task creation is part of the midnight a
client's clock never reaches, and the drone sale is suppressed on clients; the host polls a change hash and sends the
task state, and sends it whole to a joiner at its world-ready, since a change during its load
was hashed but never reached it (`coop/world/daily_task_sync`); a joiner the task cannot be sent to
yet is owed it and the host retries each second. A receiver that cannot apply a task yet keeps the
latest one and retries it each second, and drops it if its world changes first; the writes set the
task's state and pay no reward. The rewards land in the shared balance, on
[base-computer.md](base-computer.md).

### Plants

A `growingPlant_C`, a player's planted seed or a winter bush alike, is a saved actor that a tick grows on its water, sun and rain. The
host runs every plant and sends `PlantState` with its row, place and values: at once on an edge a viewer sees, such as ripening or
death, and about every 5 s while it only changes slowly (`coop/world/plant_sync`). A client's copy does not tick: its tick, the herb's
`grown` and a sprinkler's watering are refused at the script gate (`coop/world/plant_gate`), and so are the spawners that plant
(`coop/world/spawn_authority`: the winter bush, the mushroom spore, the church's herb), so any change on it was that client's
player, and it goes to the host as `PlantEdit`, naming only the values that changed. The host judges each edit before it
applies it (`coop/world/plant_edit_gate`): the key, the row and class, the sender's reach, the pot a planting names and the
bounds of the values, at a bounded rate per client; it answers a refused edit of a plant it holds with that plant's state. A
plant is found by its save key, so what a join's load brought is already the host's, and a client's edits wait until its join has settled. A client's
harvest leaves the host's plant empty and the item with the harvester. A ripe crop's harvest (a plant whose row drops a
crop and is no bush or tree) drops its yield into the world and ends the plant, and a prop born that way on a client
reaches no other peer: the client's crops gave their yield to that client's screen alone. So a client refuses the game's
harvest of a ripe crop (a watch on `actionOptionIndex`, action 4) and sends the harvest as an edit
(`plant_edit::kHarvest`); the host judges it as any edit, checks that its plant is a ripe crop, and runs the plant's own
harvest, so the yield is the host's births on every peer and the plant's end reaches every client. Every other player hears a harvest: a crop's end or a bush's emptying in `PlantState` plays the plant's own `harvestSound` on each copy, and so does a client's emptied bush on the host. A harvest of a plant the host
holds none of (another peer's harvest took it first) is refused, never read as a planting, and answered with that plant's end to
the asker alone, so its copy goes; no hint is sent with it. A bush's berries go to
the harvester's inventory, and a discard or a tree's no-op changes only the plant: those still run on the client and reach
the host as edits. `[V]` on the rig (`harness/autotest/autotest_farm_harvest.cpp`): each list_farmPlants row planted ripe
and taken by each peer; a client's press on a crop takes and sends the ask, the host runs it, and the host's yield stands on the client. Tests:
`harness/autotest/autotest_plant_state.cpp`, `harness/autotest/autotest_farm_harvest.cpp`.

### The Arirals' shrimp

From day 11 the Arirals eat a shrimp pack left out: `shrimpEaterMaster_C`'s `eat`, every 15 s, takes the shrimp nearest
the last one it ate and, unless player 0 is within 100 m of that spot or the shrimp was rendered in the last 5 s, plays
the eat sound, leaves an empty pack and destroys the shrimp (a loyal reputation stops it). Every peer ran its own against
its own player: a client's eat destroyed the shrimp for everyone through the prop destroy seam, its empty pack stayed on
that client, and a shrimp beside a client was eaten by the host's. The eater is the host's
(`coop/world/shrimp_eater`): a client's `eat` is refused. On the host one eat makes up to two attempts, the second
from the new last spot, and every attempt that could eat asks the shrimp's `WasRecentlyRendered` once: the mod answers
true, so the game leaves the shrimp by its own branch, while a client's player is within 100 m of the eater's last spot
or has the shrimp in view. Two differences from the game: the view is a cone, within 60 degrees of the streamed aim and
out to 300 m, with no test for walls, and it is asked at that moment, not over the last 5 s. A host without clients plays
the game's own rule. Nothing is kept between eats, so a joiner needs no seed, and a client keeps shrimp from the moment
its body stands on the host. `[?]` the contributor's own run of the first form, which kept a shrimp seen in the last
5 s: a shrimp beside slot 1 was eaten within 15 s before and kept after, one 150 m from every player was eaten once, by
the host, and all three peers ended on the same 2 shrimps and 9 empty packs, where before they ended on 10 and 11. The
two-player drill is `coop/dev/shrimp_eater_drill` (`shrimp_eater_drill`, reds `shrimp_keep_off=near|view|second` and
`shrimp_client_eats`), and its run passes `[V]`.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| the clock, the sky | the host | streamed; the client's clock held at zero rate |
| rain, snow, fog, wind, lightning | the host | scheduler observed on the host, cancelled on the client; the client's births killed |
| the red sky | the host | its toggle sent from the host as it returns, refused on the client |
| the Bad Sun's existence | the host | its spawn and its copy's `remove()` sent as they return, a client's own spawn refused; each peer's copy runs by the shared clock and its harm is local |
| fireflies | each peer | peer-symmetric union |
| ambient spawners | the host | refused on clients at the script-body gate; the camera-anchored ones per peer |
| a scheduled or story event | the host | observed at its verb; replayed on the client per row |
| the in-flight registry | the game, on each peer | mirrored to a joiner as a snapshot |
| an event's actors | the host | the world-actor mirror |
| the picnic's warp arrows | the host | each by its place and its end, on the fixture lane; a loaded one bound by place |
| the garage Soltomia | the host | its show, its opened and its end sent, and a joiner answered at its ready edge; a client's copy shows, throws and ends, its gameplay refused |
| the lockers' heads and corpses | the host | each change sent by the locker's place; a client's own dice refused |
| the radio tower's Ariral ship | the host | its `appear` sent and rolled for every player in its box; a client's own refused |
| the warning obelisk's fall | the host | its begin play sent; a client's own copy falls and lands, its push off and its prop births ended |
| a story box whose walk-in makes shared props | the host | the host's box sees a client's puppet; a client's own copy of a listed box refused |
| the sixth week's flyovers, and the Hole Repair | the host | mirrored; the mothership's alpha, the UFO's show and the saucer's deploy sent; the Hole's guards' shots and its Igetis's walk sent (`docs/npcs-and-kerfur.md`) |
| the ambient UFOs | the host | its timers refused on a client; its UFOs on the world-actor mirror with the host's rolled path; the Midas run relayed |
| the stolen radio tower | the host | its ticker refused on a client; the hidden state on the radio tower's fuse tower row |
| the pyramid's brain | the host | its four bodies refused on a client at the script gate; the gather relayed |
| the base alarm | whoever transitions | the trigger's own run watched at the script gate; the host canonicalises |
| the basement's pipes and flood | the host | a client's `addDamage`, `addWater` and `setLevel` refused outside the lane's apply; the bit and the level sent as they change; a client's repair asked |
| emails, the daily task | the host | one reflected append; a change-hash poll |
| the sleep events: a wake event run for a client, the waiting dreamer, a claim of its dream | the host | a client's wake and nightmare take them; the host runs the event and judges the claim |
| a host-only event's count | the host | its first begin and last end sent; a client registers one stand-in event |
| the Arirals' shrimp eater | the host | a client's `eat` refused; the host's refused near or in view of a client's player |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `ClockPose` (stream), `SkyState` | the host to all | the clock and the day number; the dome, the moon, the eye and the black hole |
| `WeatherState`, `LightningStrike`, `RedSky`, `BadSun` | the host to all | the state fields; a strike location; the red sky's edge; whether a Bad Sun exists |
| `FireflySpawn`; `RodStrikeAsk` | each peer, relayed; a client to the host | one spawn; the place and forward its lightning rod was used from |
| `EventFire`, `EventSnapshot`, `EventCue` | the host to all; the host to one joiner; the host to all | a fired row; an in-flight event; an emitter cue |
| `WorldActorSpawn`, `WorldActorDestroy`, `WorldActorPose` (stream) | the host to all | an event actor's birth with scale and blob; its death; full-rotation poses |
| `PyramidGather` | the host to all | the gather commit |
| `UfoEvent` | the host to all; the host to one joiner | a UFO's rolled path (a ball's turn and ends, a boo's flight spline), or the Midas take-off |
| `AlarmState` | either role | the alarm's active flag |
| `EmailAppend`, `EmailDelete`, `TaskNewState` | the host to all; either role; the host to all | an email; a deletion; the task |
| `FloodState`, `FloodIntent` | the host to all; a client to the host | a pipe's `damaged` or the flood's level; a client's repair |
| `DreamerState`, `DreamerClaim` | the host to all; a client to the host | the first dreamer's dream and day, or none; the dream a client's nightmare took |

## Late join

The clock streams from the connect, so a joiner's first sample once its world exists sets its time
and day number; the sky (its eye included), the weather state, the red sky's state, red or
clear, and whether a Bad Sun exists are seeded at the joiner's world-ready; the join blob already
carries a saved Bad Sun copy, and the seed settles it against the host's state.
The in-flight events arrive as snapshot entries and replay with the override; the live cues are
re-sent; the host's waiting dreamer and what the lockers hide are sent at the ready edge; every tracked event actor is re-spawned on the joiner, an ambient UFO with its rolled path, and the Midas UFO's
run is re-sent while it flies; the pyramid's gather in flight
is re-sent after its mirrors exist; the alarm's current flag is sent unconditionally, and the
joiner runs the native trigger, which is idempotent against a save that already carried it.
Emails are seeded as a delta against the blob instant; the task state is sent at the ready
edge. A one-shot cue a joiner was not present for is missed, by definition, and so is a lightning strike. The basement's flood is not one: every pipe's
bit and the flood's level are sent to the joiner at its ready edge, and the host's changes follow `[?]`
(`coop/dev/flood_drill`, arm `join`: a client that leaves a rising flood and comes back reads the host's pipes and level).

## Known limits

| Limit | Evidence |
|---|---|
| The sky's earth teleport plays its two sounds on every client (`coop/world/world_sound_sync`, EventCue ids from 100, found by the sound the host's `PlaySound2D` is given); its black hole and its light ride SkyState | `[?]` `harness/autotest/autotest_world_sound.cpp`: the cue received and the play call made on the client (the rewritten drill has not run yet); `[RD]` for the rest |
| The alien sounds are each player's own: the event is replayed, and each peer's three noisers walk around its own player, sound and leave when that player sees one. A player does not hear the noisers around another. A joiner whose world is up while the host's noisers are out is sent the event once at its ready edge (the join snapshot, one row for the three noisers) and gets noisers of its own | `[?]` `harness/autotest/autotest_world_sound.cpp`: three noisers on each peer, and on a rejoined client (the rewritten drill has not run yet) |
| Another player's harvest sounds here: the plant's own `harvestSound` is called on a copy whose crop ends or whose bush empties in a `PlantState`, and on the host's copy of a bush a client emptied; no cue crosses, and a join's snapshot sounds nothing (it carries no end) | `[?]` `harness/autotest/autotest_farm_harvest.cpp` counts the calls (`GetHarvestCounts().sounds`: one for the host's take and one for the client's asked crop on the client, one for the client's bush on the host); red `plant_harvest_sound_off`; a ripe crop that ends otherwise sounds as a harvest too, since a `PlantState` end does not name its cause |
| A joiner who arrives during a black fog gets a whole one, from its fade-in | `[?]` `coop/world/weather_fog` |
| Who stands under which flesh rain is settled when it begins, at a joiner's first pose, at a guest's leave and at a return from a nightmare or a visited map: between these a client who walks out from under one leaves it behind | `[RD]` `coop/world/flesh_rain_sync` |
| The show of the ring of six, its lights, its sounds and the floating, is seen by the host alone; a client gets the prop it makes and the ends of the six | `[?]` `coop/world/spawn_authority` refuses a client's begin play of `arg_whspawn_C` |
| A prop the host looks at does not fly at a guest: the spooker's own "not drawn for a second" test asks the host's screen | `[?]` `coop/world/spooker_sync` |
| A client that joins while a green fire is ending gets a copy without its flame, its collision or its pull at that player's eyes, and plays no ending of its own: it keeps its level's spawner, which bears nothing on a client, and gets no award. What the fire sets alight by its timer is each machine's own, the spawner's look test is asked of the host's screen alone, and the puddle that comes afterwards is each player's own | `[?]` `coop/world/greenfire_sync` |
| Several rolls are still per peer: the rare gamemode rolls (the one-percent forced quit), the server break-minigame variant, the signal scramble and the radio-tower shuffle | `[V]` no lane under `coop/world` carries them |
| The flora spawner is not refused on a client, so each peer rolls its own (the deer, walking trees, dirt holes and beehives are the host's, `coop/creatures/ambient_creature_sync` and `coop/world/ambient_fixture_sync`, and so are the walking mannequins, whose spawner is a row of `coop/world/spawn_authority`) | `[V]` no row of `coop/world/spawn_authority` names it; the table in `docs/npcs-and-kerfur.md`, "Which spawners a client refuses" |
| A plant runs on the host's sun, rain and view of the world alone: a client refuses the bodies that change a plant on their own (`coop/world/plant_gate`). A fruit a client's toolgun forces on a plant that bears fruit as props stays on that client, as the prop it spawns does not cross; the host grows its own at its next ripening. What a client's copy shows between two gradual sends can be up to 5 s old | `[V]` `coop/world/plant_sync`; `tool_plantFruit_C`; `[?]` `coop/world/plant_gate` |
| Rain falls inside the base for a player standing indoors, the host included: the game's own effect, the same in single player. The rain emitter follows the player's camera and spawns its drops around it, below the roof's rain-collision mesh, which stops only drops falling onto it from above | `[V]` `coop/world/weather_rain` never moves the emitter or the camera; `[RD]` the decompiled day-night cycle's emitter move |
| A client that joins during a vent crawl gets the crawler from the join census but not the crawl's sounds, the vent's swing or the door's power, which start from the crawl's one cue; the crawl was forced through the eventer's own verb, not reached by the day 5 schedule | `[?]` `coop/world/vent_crawler_sync` |
| The ball appears above the host's camera, and Joel's roll looks for a player at the radio tower's top on the host, so both follow the game's player 0, which is the host | `[RD]` the gamemode's `ufo_ball` and `ufo_joel` |
| A joiner's UFO copy starts its flight from the beginning, so it trails the host's by the time the UFO had flown | `[?]` `coop/world/ufo_sync` |
| Trigger-volume fires (a bed event, a scare a player walks into) run per peer, as the single-player design intends | `[V]` by design, not a gap |
| A guest hears one throwing sound of the jumping alien, not one on each prop; the player nearest a radar blip is measured from where it stood when the host recorded it, and it jumps up to 20 m about its birth point; a church struck down on the host stands whole on a guest's screen until they join again; a guest's protection volume of the church throws its own harmless bolts while it is angry | `[RD]` the scripts of `alienJump_C`, `fakeRadarWalker_C`, `outsideChurch_C` and `stolasProtectionVolume_C` |
| A guest's photograph of the Ariral ship gives no reputation. The horde's warnings, music and achievement are the host's alone. A spooky pumpkin a guest takes is counted for all and read by that guest alone. A joiner during the flyby sees it from its start, cut by the host's end. The Halloween master's other rolls on a guest stay as they are | `[RD]` `arirShipAppear_C`, `zombieHordeController_C`, `prop_spookyPumpkin_C`, `halloweenMaster_C` |
| A strike a client's own game bears (a zeus bolt, the lightning tool, the stolas protection volume) is a show for that client alone: it does no damage there and no other player sees it | `[?]` `coop/world/weather_lightning` |
| A guest's own lightning rod bolt is its game's alone: where a prop or a body stands elsewhere on the host, the host's strike lands elsewhere, and the guest is not shown it | `[?]` `coop/world/rod_strike` |
| Only the pyramid and the alarm have had the one-event-at-a-time pass; every other event rides the generic lanes on the per-row replay policy | `[V]` `coop/world/event_fire_sync`, the replay allowlist |

## Code map

| Concept | Files |
|---|---|
| the clock and the sky | `coop/world/time_sync`, `coop/world/day_edge`, `coop/world/sky_sync`, `ue_wrap/world/daynightcycle`, `ue_wrap/world/profile`, `ue_wrap/world/event_list`, `ue_wrap/world/skysphere` |
| weather | `coop/world/weather_sync`, `coop/world/weather_rain`, `coop/world/weather_fog`, `coop/world/weather_lightning`, `coop/world/rod_strike`, `coop/world/storm_target`, `coop/world/weather_redsky`, `coop/world/weather_badsun`, `coop/world/weather_event_births`, `coop/world/flesh_rain_sync`, `ue_wrap/world/flesh_rain`, `ue_wrap/world/directionalwind`, `ue_wrap/world/bad_sun`, `ue_wrap/world/lightning_strike` |
| the world's holidays | `coop/world/holiday_sync`, `ue_wrap/world/game_mode` (the four flags), `ue_wrap/devices/atv` (an ATV's `april1st`); `coop/dev/holiday_drill` |
| fireflies, the spawners and the lockers | `coop/world/firefly_sync`, `coop/world/spawn_authority`, `coop/world/locker_contents_sync`; `coop/dev/locker_contents_drill` |
| the prop that flies at a player | `coop/world/spooker_sync`, `coop/player/guest_view` |
| the green fire | `coop/world/greenfire_sync`, `ue_wrap/world/greenfire` |
| events | `coop/world/event_fire_sync`, `coop/world/event_active_sync`, `coop/world/creature_event_relay`, `coop/world/event_cue_sync`, `coop/world/vent_crawler_sync`, `coop/dev/event_trigger` |
| event actors and the pyramid | `coop/world/world_actor_sync`, `coop/world/world_actor_mirror`, `coop/creatures/piramid_sync` |
| the ambient UFOs | `coop/world/ufo_sync`, `coop/world/spawn_authority` (the gamemode's five timers); `harness/autotest/autotest_ufo.cpp` (`ufo_drill`) |
| the stolen radio tower | `coop/world/fuse_tower_stolen` (the ticker's refusal), `coop/world/fuse_tower_kind`, `ue_wrap/devices/radio_tower`; `coop/dev/tower_drill_radio_stolen` |
| the alarm, emails, the task | `coop/world/alarm_sync`, `coop/world/email_sync`, `coop/world/daily_task_sync`, `ue_wrap/world/email` |
| the basement flood | `coop/world/flood_sync`; `coop/dev/flood_drill` |
| the garage Soltomia | `coop/world/soltomia_sync` |
| the sixth week's flyovers, and the Hole Repair | `coop/world/flyover_sync`, `coop/creatures/npc_world_enum`; `coop/world/hole_sync` |
| the Cookier | `coop/world/cookier_sync` |
| the Ariral ship, the Antibreather's cave and the pumpkins | `coop/world/event_show_sync`, `coop/world/cave_rock_sync`, `coop/world/halloween_sync`, `coop/props/prop_act_halloween`; `coop/dev/story_two_drill` |
| the sleep events | `coop/world/sleep_events`, `ue_wrap/actors/sleep_event_actors`; `coop/dev/sleep_events_drill` |
| a host-only event's count | `coop/world/host_event_presence` (fed by `coop/world/event_active_sync`) |
| the Arirals' shrimp | `coop/world/shrimp_eater`; `coop/dev/shrimp_eater_drill` |
| tests | `harness/autotest/autotest_weather.cpp`, `autotest_fog_probe.cpp`, `autotest_eventforce.cpp`, `autotest_alarmforce.cpp`, `autotest_vent_crawler.cpp`; the pyramid drill, `coop/dev/pyramid_drill`; the event drill, `coop/dev/event_drill`; the world roll drill, `coop/dev/world_roll_drill`; the lightning strike drill, `coop/dev/strike_drill` (`strike_drill`, red arms in `strike_red`; its rig proof is owed `[?]`); the lightning rod drill, `coop/dev/rod_strike_drill` (reds in `rod_strike_red`); the host-only events' drill, `coop/dev/event_cue_drill` (one arm per event the EventCue lane shows a client, and a rejoin arm; its rig proof is owed `[?]`) |
