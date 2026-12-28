# NPCs and the kerfur

## Purpose

The creatures: how a host-owned character reaches the other peers, the creatures each peer owns
for itself, the killer wisp, the roaches, and the kerfur robot, the one entity in the game that
is both a character and a prop. What the robot's owner can make it do across peers, and what is
not synced. The event actors that are not characters (the walking pyramid's body, the meteors)
are on the events page.

## How it works

### Host-owned characters

The host runs every shared-world creature's AI, and a client spawns none of its own: a hook on the
engine's deferred-spawn call refuses an allowlisted class there, but for our mirror, the save load's,
a visited map's and the births that are each player's own (`coop/world/shared_births`). On the
host a catch on that call enrols every creature born there, whoever bore it, but the births each
player's game makes for itself: it allocates the element and broadcasts it at the next pose tick
(`coop/creatures/npc_world_enum`, `npc_sync`) `[?]`. Characters that loaded with the level are
enrolled by a walk at the join edge, and a creature in a visited map is left to its visitor. A
save-persisted character, the kerfur above all, is materialised on a joiner by the game's own save
load at an unpredictable moment, so the joiner adopts its own local twin by class after a deferred
poll instead of spawning a second one (`coop/creatures/npc_adoption`).

On a client the mirror is the game's actor with its brain parked: the movement tick off, with the
actor tick kept where the class's tick is per-viewer cosmetic, such as the wisp's fade and bob
(`ue_wrap/actors/wisp`). The kerfur Omega's mirror has its event graph refused too, but for what a
viewer sees and the guest's own pat and equipment; its face, its murder mode and a
coloured one's colour are the host's, sent as looks (`coop/creatures/npc_mirror_omega`, `ue_wrap/actors/kerfur`)
`[V]` (`kerfur_colour_drill`). What it holds is the host's prop, sent as a look that names it: each copy attaches
its mirror of that prop to its hand as the game's own take leaves it, waiting for the mirror's bind when the look
comes first and for its arms to be posed when nobody looks at it (`coop/creatures/kerfur_held`) `[V]` (`kerfur_colour_drill` held). A coloured box's colour is the host's too, and a guest's pick on it is asked of the host
(`coop/props/prop_act_kerfur_colour`) `[V]`. The zombie family, the fossilhound
and the eight coloured wisps go further: a mirror's event graph is refused but for what a viewer sees (the footstep, the
zombie's climb, the hound's per-viewer loop, a wisp's fade and look; `coop/creatures/npc_mirror_brain`; the wisps' effects on a guest, `wisp_field` and `wisp_touch` `[V]`). What a parked
creature shows on the host from inside a run its mirror refuses (a sound, an effect, a montage, an audio
component's play or stop, a particle burst) crosses as `CreatureShow` and is played on the mirror `[V]` (`show_drill`)
(`creature_show_host`, `creature_show_copy`). So do an effect hung on one of its components, a sound heard everywhere
and a particle's stop `[?]`; a looping sound with no place is not sent. A blow's own sound and effect, placed at the struck point, go to every
guest but the one who struck, whose machine has played them `[?]`. The zombie family's skin and the gait it walks with
cross as looks, each a place in the class's own asset list, so every guest sees the host's `[?]`, and a helmeted zombie's
armour crosses as one, so its helmet falls on every guest `[V]`. Whether a zombie or a fossilhound is hidden and solid is
the host's as well, its spawn already saying a hidden one, so a creature that waits under the ground is not seen on any
screen `[?]`. A zombie's climb out of the ground is told as where its timeline stands; the copy starts its own there and
the mesh climbs as the host's does, a guest who joins in the middle of it included `[?]`. The Geom Octa is parked the other way
round: its BeginPlay, tick, timelines and sounds run on a mirror, with its actor tick kept for the turn toward its
target, and only the twelve entries that decide (the wander, the target, the leave, the fire verdict) are refused
`[V]` (`octa_drill`). What the host decides crosses as `GeomOctaEvent` (`coop/creatures/geom_octa_sync` on the
host, `geom_octa_relay` on a client) and runs in the mirror's own Blueprint; a joiner mid-attack is replayed it
(`docs/coop-entity-expression-map.md`). The Krampus,
the Mushroom Duende, the gore slithers (their cheese kind too) and the antibreather are parked as
the zombie is: a copy runs what shows the creature (the footstep, the squirm, the antibreather's gait and
its check of what this camera sees) and nothing that decides `[?]`. The Duende's pose in the ground and
its hidden flag, and the antibreather's mouth mushroom, cross as looks, and each guest whose copy of the
Krampus is born is told it is there `[?]`. The Krampus's mesh shows to its owner alone, which its
BeginPlay makes this machine's player, so a copy's set-up does the same `[V]`. What any of them does to a guest is the host's hit, delivered
(`coop/player/player_damage`); the stab and the slap sound for the player hit and not for the host, and
the Krampus stabs the guest who walks into it, not the player it last hunted
(`coop/creatures/krampus_stab`) `[?]`. The following Ariral, the pig beater and the slapper are parked the same way.
The host's Ariral takes what a guest beside it holds: a guest's hand holds nothing on the host's side, so the host
asks the guest to let go, and the thing that then drops is the one the Ariral takes, eats or throws
(`coop/creatures/follower_host`) `[V]`. It punches a guest whose hand is empty and passes by one lying down `[V]`.
With several players within its reach the game's graph meets the first its overlap answers and nobody else, so one lying down
kept it from the rest; the host's looks at them all and meets one it can punch `[V]`
(`rows_drill=followpair`, red `follower_red=first`), else one whose thing it can take `[?]`. Every 30 s each peer's log says where such a creature stands, whether it is hidden, what it wears
(its own look is a cloak, `mat_arirCloak`, hard to see on every machine), whom it follows and what its last look came to.
What it carries moves on every guest `[V]`; what it shoves does too `[?]`. A guest who lets the request pass for 3 s is
punched, and that hold is not asked about again `[?]`. A slapper the host's game makes for the host alone stays off a
joiner's screen and passes a guest by `[V]`. The Ariral that steals the Ariral gun is the host's too: a guest's game
makes none, and a guest's copy runs only its footsteps, so one thief comes and every guest sees the gun go with it
(`coop/creatures/gun_thief_host`) `[V]`. A gun in a guest's hand it asks them to let go of, one they carry by E it
waits for, it walks after whoever carries one off, and its one punch on a guest is delivered to them `[V]`. A thief that
goes without the gun leaves it in a guest's hand `[V]`; the host's own hand loses it, as in a game alone. The mod
differs on purpose: a gun that vanished from a guest's hand after the thief had gone would read as a fault. Wolfgang,
the cave centipede, is the host's with its young: only the head crosses, and a guest's copy births and
pulls its own body and hunts, kicks and opens nothing `[V]` (`wolfgang_drill`). The host
streams the characters that move in a pose batch every tick (one at rest goes for a tenth of each second,
`coop/creatures/npc_pose_rest`), read in turns when more are tracked than a batch
holds, and the mirror interpolates it in the same window a remote player uses
(`coop/creatures/npc_pose_drive`), moved every 2nd frame past 50 m of the client's view and every
4th past 100 m, a zoom counted as nearer (`coop/creatures/npc_mirror_pace`); a landing edge that depends on movement-component state is
replayed from the stream. A destroy on the host is broadcast; a character that destroys itself
inside its Blueprint is told by the engine's end of play (`coop/element/death_seam`) and retired the same way `[?]`.

The Arirals' reputation, one number in the save, is the host's (`coop/world/arir_rep_sync`): each change goes to every
player and to a joiner, and a guest's own game changes nothing. A guest's swing counts as the host's own does: with the
rule of extreme combat on any swing, else one that hit something; each following Ariral in reach of the guest hears it,
paced by the tool's own reload `[?]`. Washing the Arirals' graffiti reaches the shared number too,
since the host destroys its own decal at a guest's wash `[?]`. Known limits, each the guest's alone before this too: a
photo of the Ariral ship, a boar it kills, a firetank, a night on the Ariral pillow and the cheat menu's plus or minus 5
do not reach it `[?]`.

### Creatures each peer owns

Some creatures are designed to stalk the player: the spawner rolls on the world, but the whole
behaviour loop reads the local player. Suppressing them on clients would delete the encounter,
and rolling them on the host would anchor them to the wrong player. So each peer keeps its native
roll, owns the entity it rolled, and broadcasts it so every other peer renders a display mirror
(`coop/creatures/owner_entity_sync`). The first member is the night stalker, the eyes that watch
from the dark.

### Which spawners a client refuses

A connected client ticks no shared-world spawner and rolls no shared-world spawn RNG: shared
content arrives over the wire, or it is not shared. `coop/world/spawn_authority` is the single
owner of that suppression: each row of its table is a body a client must not run, a spawner's
tick or its entry function, refused at the script gate by a watch on the row's class and function
names. A row therefore holds for every instance, one that streams in late included, on every
dispatch route of the game thread, where the gate fires and every spawner body runs, and for a
class the game re-creates with each world. The refusal is gated on a running client session, so
leaving one leaves nothing to restore.

| Spawner | On a client | Why |
|---|---|---|
| fossilhound | tick refused | the host mirrors the product |
| insomniac | runs on every peer | a sleepless player's own: rolled from its sleep, beside and at its own player, never mirrored |
| cockroach master and summoner | tick, summon and timers refused | its tick also drains and destroys shared food props; `coop/creatures/roach_sync` drives the client's population |
| mushroom master and spawner | spawn refused | they spawn at their own world transform; the host's mushroom crosses as a prop under its key, and a client's own spawner makes nothing on either peer `[V]` (`harness/autotest/autotest_mushroom`) |
| yellow wisp spawner | tick refused | anchors on a random navmesh point; the product is host-mirrored |
| sky wisp spawner | tick refused | absolute map coordinates, not player-anchored |
| night egg spawner | tick refused | a weighted night roll mints one egg at random absolute map coordinates; the host's egg is enrolled as every creature's birth is `[?]` |
| jellyfish path | spawn refused | its seven fish are made inside its graph; the host's run is mirrored through the spawn catch |
| vent crawler, grays, eggs, tentacle balls | gameplay entries refused (BeginPlay, tick, overlaps, AI and despawn verbs); the AnimBP and the pose stay | on a client they exist only as host mirrors through the npc lane's allowlist. A ball's and a gray's copy gets back what its refused BeginPlay also set up: the mesh on its spring arm, the ball's chatter and the gray's hum, on each machine's own waits (their rows in `npc_mirror_families`, `ue_wrap/actors/creature_voice`; drill `gray_ball_drill`). The crawler's crawl is the host's (any player's body in its box starts it there), and a client plays what its graph plays beside the pose: the vent steps, the steps along the crawl, the metal break and its burst, the vent's swing and the signal room door's power, from one EventCue at the crawl's start (`coop/world/vent_crawler_sync`) A peer that joins mid-event gets every living creature from the npc lane's join census; the event's own scene is not replayed |
| the siren post (`sirenpost_C`) | its tick refused on a client | it walks while off screen, by each machine's own view, so each player's post and radar dot stood elsewhere; the host's walks, and its place and its normal's turn cross each 0.5 s it moves and to a joiner at its world-ready (`EventCue` 125 and 126; `coop/world/sirenpost_sync`; a joiner's took the place at its world-ready, where before it waited for the post's next step). The host's view alone gates the walk. `[V]` (on the fork's build with a radar probe: before, the three peers' dots stood up to 60 m apart; after, within the last half second's walk) |
| the super fog's Thunder Wisp and the TriFO (`HoelUfo_C`, `ufo_trifo_C`) | the super fog's `spawnUfo` refused on a client | the super fog (`superFog_C`) and the signal screen (`analogDScreenTest_C`) mint them inside their graphs, so neither crossed; they are catch sources now, scoped to these two, and both classes cross as world-actor mirrors. A client runs its own super fog while the host's stands (`coop/world/weather_fog`), its own Thunder Wisp refused, and the Wisp's zap on a puppet is delivered. The host's zap's beam and thunder play on every client (`coop/creatures/wisp_zap_sync`, EventCue 174 and 175: a zap aimed at a marker, its push refused; drill `wisp_zap_drill`, red `wisp_zap_off`). `[V]` on the fork's build of the same change (before, neither reached a client; after, each peer had the one super fog, the host's Thunder Wisp and the host's TriFO, a joiner too) |
| the ghost log, the telephone booth, the sheet ghost and William the Protector (`log_C`, `teleBooth_C`, `gost_C`, `goat_C`) | the log's tick, `check` and `Teleport`, the booth's `Timer`, the ghost's `Teleport` and `SetVisibility`, and William's `lookPlace`, refused on a client | each moves itself by its own random roll (the log vanishes and comes back elsewhere, the booth and the ghost jump, William's stand leaves its pedestal), so each player's copy stood somewhere else. The host's roll; each one's place, turn and hidden or shown state cross as it changes and to a joiner at its world-ready (`EventCue` 127 to 129), and the log's vanish and return as they start (130; `coop/world/wanderer_sync`). `[V]` (the fork's entity probe, every peer running the four rolls itself: before, three places per entity; after, the host's on all three peers, the late joiner too) |
| the madness combat event's grunts (`prop_grunt_C`, by `madnessCombatMaster_C`) | the master's tick, `spawnGrunt`, `killed` and its track's end refused on a client's copy, and the births of its guns with them | the event is made around player 0: its five guns, its grunts and their steering, its count and its track. The host runs it and says when it starts, each kill and its end (`EventCue` 190 to 192, `coop/world/madness_sync`); a client's copy of the master shows the count and plays the track. Each guest gets five guns of its own once in an event, by the name it proved at admission, and one who is dead or on a visited map gets them when back and makes no zone meanwhile `[?]`. A roll of the master's tick is one grunt for each zone (the players within 100 m of one another), made about one of them and chasing that one; the bonus grunt of each fourth kill is one, in one zone. The guns and the grunts cross as props; a gun's copy destroys itself in a world with no master, so a joiner is told of the event ahead of the prop snapshot. `[V]` (`madness_drill`, both arms) |
| The Body and the Mushroom Duende (`theBody_C`, `npc_funguy_C`) | the gamemode's `tickerBody` and `tickerFunguy` refused on a client | two timers of the gamemode that roll a random map point and mint there; each player had their own and none of the host's. The Body is a gamemode catch output and a world-actor mirror; the Duende, a creature, is enrolled at its birth on the npc lane. `[V]` (entity probe: before, each peer had its own Bodies; after, every peer had the host's two at its points) |
| the Mimic (`prop_impostor_C`) | the impostor master's `gen` refused on a client | the level's `impostorPropsMaster_C` mints a Mimic at a random point on its timer; a client's own stood beside the host's. The host's crosses as a prop. `[V]` (entity probe: a client grew its own before) |
| gray controller, balls follower, super egger, the gore slithers' spawner | the mint and activation bodies, and the slithers' `spawn`, refused | the bodies do more than bear (`spawn` puts a dirt hole and props beside its slither), so they are refused whole, with the creature birth rule behind them (`coop/world/shared_births`); the blue brain cheese's tick, its slither roll, is refused on every copy, the held one too (`coop/props/food_tick_gate`) `[?]` |
| the Firetank and its box (`firetank_C`, `firetankDeploy_C`) | the box's `spawnParts`, and the Firetank's drive, sight, fire and collisions, refused on a client | listed world actors, so the host's cross, the Gray Invasion's too. The box's height and its fall so far come with the copy's birth, and the copy falls by its own tick. The flame is switched by the host's (`EventCue` 184) and burns nobody on a copy; its ignite of a guest's body goes to that guest, once a second. One in the host's save is enrolled as a guest joins, and the guest's own load of it refused (`coop/creatures/firetank_sync`). Open: a guest's blow does not hurt it, a guest it runs over is not thrown down, its copy's treads and arm do not move, and no guest has its corpse (`firetankCorpse_C`, left at its death) or the saucer that takes it away once its fuel is spent (`ufoAbducter_C`). `[V]` (`firetank_drill`) |
| black orb spawner | tick refused | its tick counts the local player's laps around it and, past 240, mints an orb 200 m from that player's camera: a client's own would be a private orb. The host counts each client's laps by the same rule, from the client's streamed eye, and mints that client's orb, which crosses as any orb (`coop/creatures/orb_authority`) |
| firefly | left running | anchored on the local player's camera: each peer owns its roll and the others render a mirror |
| pinecone | left running | rolled by each peer's own spawner around its own camera and made by the host: a client's drop or crystal is never born, its birth refused and its product and place sent (`coop/world/spawner_roll_intent`), and the host's drops cross as keyed world props `[V]` (the drill `spawner_roll`); a visited map's stay the visitor's `[?]` |
| eyer | left running | it stalks its own peer's player: each peer owns its eyer and the others render a mirror that decides nothing (`coop/creatures/owner_entity_sync`); an eye that turned angry on its owner's machine still looks calm on the others' |
| underground garbage | `timer` refused once the client's world is announced (`coop/world/bury/bury_choke`) | its mounds are the host's: the host holds them and a joining client binds its save-loaded copies to them; a client's own roll would be a mound the host never made |
| deer, walking tree | tick refused | they roll absolute map points, so the host rolls and the npc lane mirrors (`coop/creatures/ambient_creature_sync`); a client's own roll would be a second, unsynced creature |
| hexahive | tick refused | a hexahive is a field of dirt holes, so the host's holes cross by place (`coop/world/ambient_fixture_sync`) |
| beehive | the timer's handler (`spawn`) refused | it runs on a repeating timer with no tick to take off, so the row is on the handler. The host's branch crosses by place and by the key its nest was born with, its nest as a prop; a joiner binds the loaded branch of that key, spawns a copy only when none is, and a census-end ends the loaded branches the host lacks. A class that answers to its name only after the births record began is seeded when it first does (`coop/world/ambient_births`), so the host names every standing branch; before, a joiner's census ended all 21 of the rig save's `[RD]` (the fork's run of the same change: 0 ended) |
| sus hole | left running | rolled by each peer's own spawner around its own camera and made by the host: a client's hole is never born, its birth refused and its place sent (`coop/world/spawner_roll_intent`), and the host's holes cross by place (`coop/world/ambient_fixture_sync`) |
| walking mannequin | tick refused | its tick is the only root of the spawner's graph, so the walker's spawn, its delays and the reap of its walkers are refused with it `[?]`. The host's walker crosses as a prop, its brain gated on a client (every entry of its graph but the begin play and the destroy is refused, and its nav pawn takes no controller, `coop/creatures/walker_brain` `[?]`), and the host's drive stream carries its walking. A walker freezes while any living player looks at it, its prey or not. Each client judges the game's own test (`bpCodeLib.isBoxInFrustum` and the mesh's `WasRecentlyRendered`) on every walker copy it has, each frame, and sends the level as `WalkerSeen`: a new copy's first judgement, then a "seen" at once, and an "unseen" once it has held for 100 ms. The host keeps one bit per walker and client, and at each of the walker's own gaze reads (post hooks that act only at the walker graph's pinned calls) answers true while a client that is alive and within 300 m of the walker says "seen"; with none the host's own camera answers, as in single player. The hooks are armed only while some client's bit is set, so a host alone runs the game's own walker (`coop/creatures/walker_gaze_host`, `walker_gaze` `[?]`); the walker's own timer then releases it, as in single player, and an angry walker ignores every look. The host sends `WalkerState` {key, `looking`, target slot} when it claims the walker, on each edge of either field (the `looking` edge is the Blueprint's own damping write, a post hook on `SetAngularDamping` armed only while a walker is held, `coop/creatures/walker_state_host` `[?]`) and again to a joiner at its ready edge; a client writes `looking` onto its copy's `anim.stand` and holds a state whose copy is not born yet until the prop lane binds it (`coop/creatures/walker_state_client` `[?]`). The walker's anger does not cross: its `looking` reads false while it is angry and crosses as such. The ticker's statue route runs on the host alone: the statue's end, the broken mannequin left in its place and the walker at a spawn point nobody sees each reach a client on their own lanes |
| bp7, bush, tick | left running | the product has no mirror of its own for these, and refusing a spawner whose output nothing replaces would just remove the content |
| winter bush ticker | spawn refused | its timer plants one bush on a random trace, and a bush is a `growingPlant_C`: the host's crosses as `PlantState` (`coop/world/plant_sync`, `docs/events-and-weather.md`), so a client's own would stand beside it under another key `[?]` |
| mushroom spore | hit refused | a spore's hit plants a `shroom_7` plant where it lands. The host's plant crosses as `PlantState`; a client's own spore hit is refused and plants nothing on either peer `[V]` (`harness/autotest/autotest_mushroom`, driving the spore's hit on grass) |
| outside church | herb roll refused | `trySpawnHerb` rolls the stolas herb while it rains; the host's herb crosses as `PlantState` `[?]` |
| outside church | lightning roll refused | `fireLightningAtPlayer` puts an analyzer around player 0 that then strikes: the host rolls it, around one player it picks (`coop/world/storm_target`), and the strike crosses as `LightningStrike` `[?]` |
| plants, sprinklers, growth area | tick, the herb's `grown` and the sprinkler's watering refused | not spawners, but what changes a plant on its own: the host runs them and sends the result (`coop/world/plant_gate`); the growth area's glow, which its refused tick does not spawn on a client, crosses as an EventCue born at the plant (`coop/world/event_cue_sync`) `[?]` |
| rune places, arg places, Christmas tree, sugarcane grower, altar | the rock's overlap, the shrimps' check, the ring's begin play, the gifts, the boots and the two ticks refused | the level's own rolls over what every peer shares: the host rolls (`docs/events-and-weather.md`, "Who rolls") `[?]` |
| spooker | `launch` refused | the prop that flies at a player: the host rolls it around one player it picks and streams what it pushes (`coop/world/spooker_sync`) `[?]` |

### The Furfur

The Furfur (`wendussy_C`) stalks one player from afar and fades once that player spots it. Its
graph reads "the player" through player 0's camera, so the host chooses whom each one haunts,
met at its first `move` or `appear`, and answers its camera reads with that player's body
(`coop/creatures/served_player`, the camera seam). The natural one picks a random player each time
it hides. A wend skull's ten haunt its burner: the client whose light the host ran on it, the
player whose press started its microwave, the player dragging or holding it, or the client whose
release last put it down; the nearest player when none is known. The one a toilet bears at 03:33 is its
own player's `[?]`: the host's haunts the host, and a client's runs on that client alone. The host does not draw a Furfur
that haunts a client; it tells that client alone when it shows or vanishes, and the client's copy
shows and fades. A client's copy never runs its own `move` or `appear`, and neither does the Furfur the map
places in every game (the host's crosses as a copy). Its own sight test still
runs: the copy fades and the client asks the host by the copy's id, and the host's judge (the
sender alive, the Furfur haunting it, shown and within 300 m of its body) runs the Furfur's own
`disappear`, whose bones and totem cross (`coop/creatures/furfur_haunt`, `furfur_sight`). `[V]` the
`furfur_drill` arms.

### The killer wisp

The host's killer wisp always grabs and kills the host's own body: its verbs address the main
player, never the target it acquired. The host lane reads each wisp's attack state and classifies
the target through the player registry, picks it among the players alive in reach, and has the
wisp's own `moveToTarg` walk to it, since a target only written is never walked to. While the
target is a client the wisp's `canReach`, which asks about the host, is answered no, so its graph
never grabs the host; the lane closes on the client itself and sends the
victim a grab message, and the victim dies for real on its own machine after the host's fixed
delay (`coop/creatures/wisp_attack_sync`, `coop/creatures/wisp_tear_mirror`). The bodies go
where the native choreography puts them on every screen: the victim replays the capture against
its own player and its wisp mirror, and the host and the third peers hold the victim's puppet at
the wisp (`coop/creatures/wisp_grab_hold`). The tear plays on every peer's wisp mirror. Then the
wisp's hunt is over and it goes on every screen, when its victim leaves mid-grab too; after a kill of the host it goes
once the host lives again, so the game's own achievement for that death is given (a host with no guest keeps it, as the
game does). A grabbed victim is no candidate for any wisp until it has died, lives again and its revive protection has run
out (`wisp_hunt_drill`); one whose death never took is free again 5 s after the grab `[?]`.

### The black orb

The orb event's orb (`npc_orborb_C`, minted by `blackballSpawner_C`) is the host's, and so is its
encounter. In the game a player's touch stops the orb and plays its timeline (about 5.1 s with the end's own delay), whose
end reads the player's camera: the orb behind the view destroys itself, the orb in it ends the run
with a quit. Here a client's copy never reacts to a touch and its timeline end runs nothing. The
host lets its own player's touch run as the game runs it, and begins the encounter itself when a
client's body touches its orb; every client's copy then runs its own begin (`OrbEvent` Begin), so
it stops, fades in and sounds as the host's does. At the timeline's end the host reads the
toucher's view (its own camera, or a client's streamed eye and aim) with the orb's own test and
destroys the orb whatever the verdict. A client's own spawner is refused (the table above), so every orb a
client sees is the host's; the host counts every player's laps round the spawner, a client's from
its streamed eye, and mints a client's orb 200 m from that client as the spawner would. A caught player is revived through the run end's usual
answer, on the host directly or on the client by `OrbEvent` Death, and nobody's game closes; when
that answer cannot run (its verbs, the dead flag's offset or the session missing) the player is spared and the
log names the missing piece once, since the game's own end quits the whole process
(`coop/creatures/orb_authority`). A joiner during an encounter is owed nothing: the encounter is about five seconds,
the copy born inside it stands where the host's pose puts it, and the host's destroy takes it, as MTA replays no
one-shot event to a joiner `[?]`. The last guest's leave keeps the encounter: a toucher who is gone is spared, never the host judged for him `[V]`. `[V]` on the rig (the probe `orb_drill` replaces): a client that walked into the host's orb with
its view away from it was spared, and with its view toward it was caught and revived; the orb was
gone on both peers either way.

### The living Erie

The living Erie (`eriePlushLive_C`, and its evil and good forms) is a creature, and the host's. An Erie hold
(`prop_erieHold_C`, the evil and the good one) mints one at its begin play, an Erie plush (`prop_eriePlush_C`) turns into
one, and the Erie mints its forms, its drag, its chop, white fire and the props it steals or throws. It crosses on the
creature lane like every creature here: a client's copy has its graph parked (`coop/creatures/npc_mirror_families`), so it
decides nothing, and is posed from the host `[V]` (`erie_drill`). What its graph would have shown is carried: the food it
holds while it eats, its carrying arms and its mesh's own turn `[V]`, whether it is solid and how far it lies splatted
`[?]`. The thing it steals is seen by nobody, in a game alone too. Its montages, sounds and attached effects cross as
creature shows `[V]`, its particles too `[?]`.

The drag, the chop, a dug Erie's rise and the white fire stay world actors. The one birth rule holds for the whole family
(`coop/world/shared_births`): the host's are mirrored, and a client's game bears none but the evil hold's drag at its last
hit, its own shot. The bodies that also end the copy, take or drop a prop, or earn an achievement are refused on a client
too (`coop/world/spawn_authority`): the hold's mint a frame after its begin play, which itself runs so the copy is a whole
prop; the plush's turn; the Erie zone's tick; and a dug Erie's rise `[?]`.

A swing or a shot at a client's copy is a creature hit like any other: the hit lane sends it and the host runs the Erie's
own `addDamage` (the swing `[V]`, the shot `[?]`). A feed and a cut are asked of the host (`coop/props/prop_act_erie`, a
family of the held and world prop acts, target the Erie) `[V]`. Each is cancelled on the copy and run by the host on its
Erie, with the Erie's own body. A feed is asked only where that body would take the item: the held thing is a food (any
prop for a super eater) and the guest's copy holds no food up; otherwise the press does nothing and the item stays `[V]`.
A feed names the press by a number and the held item by the hash of its class and name, and one is in flight: the host
compares the hash with what the hand lane held for that guest as the ask arrived, since the hand empties right behind it,
builds the item in the guest's puppet's hand (`coop/player/hand_carry`), and spends that hold only once the Erie has eaten
it `[V]`. The guest's item leaves its hand at the press, as the game's own body destroys it there. The guest keeps the
hand's record until the answer: "eaten" ends it, and any other end (a refusal, a run that took nothing, no answer in
10 s, the link's end) gives it back, at once into an empty hand and otherwise once the hand is empty `[V]`. An item still owed
when the link ends is lost. While the host's Erie runs that feed it reads the guest as the player, so after eating it
turns to whoever fed it `[V]`. A cut needs a knife in the guest's hand. One press with a knife both cuts and swings: the
cut is asked and that hit is not sent `[V]`. Any other damage on a copy is dropped.

The use menu's pick-up is asked of the host too, by a guest whose grip is empty (`coop/creatures/erie_carry`). The host runs
it on the guest's puppet: the Erie becomes its drag, gripped by the puppet's own physics handle, whose target the host
gives each tick from the guest's view, as for a carried trash clump (`coop/player/puppet_hold`). The drag is the host's, so
its poses reach everyone, the carrier too, and it lands and becomes an Erie again by its own body `[V]`. `ErieCarry` tells
the carrier which drag it holds and that the hold ended. Until then its use press asks the host to let go and its fire press
to throw (`ThrowIntent`, the clump's message) `[V]`. Neither press reaches the guest's own body, so a thing in its hand is
not used by it `[?]`. A carrier that falls lets go `[V]`, one that leaves too `[V]`, and the
host's own hand takes the drag from a guest's `[?]`. A mirrored drag's collect, which would put the Erie into the hand as an
item, is refused with a line, "You can't carry the Erie." `[V]`.
A host's own acts run as in the game, with or without guests. The last guest's leave ends the asks and keeps the Erie.

One gap stays `[?]`. An Erie plush a guest holds is shown on the host by a copy, which
can turn into an Erie on its own: everyone then sees that Erie, and the guest still holds the plush, whose own turn is
refused.

A joiner gets the standing Eries with the host's other standing creatures, and the family's drags, chop and rises are
enrolled once, when the session's world has settled, so the join snapshot carries them. A guest's own save load of the
Eries, drags and rises is refused, so it holds the host's alone `[V]` (`coop/dev/erie_drill`). The rest of the Erie
plush's own life, the Erie hook and the angry flesh are still each machine's.

### The Easter event

Seven carrots in the old well launch the ominous bunny out of it (`easterZone_C`). After its first talk it has an egg laid at each egg place, takes them back one by one,
and goes after its goodbye; an eaten egg brings the angry bunny instead. All of it is the host's: the bunnies are listed world actors (`coop/world/world_actor_sync`), the
eggs and gifts are the host's props, and a client's own zone, egg places and bunnies lay nothing (`coop/world/spawn_authority`). A talk heard out on a client and an egg
given there are asked of the host (`PropActFamily::EasterBunny`, `coop/props/prop_act_easter`), which runs the bunny's own body for them; an act already done is granted
and runs nothing. A given egg is in the client's hand, so the host judges what that hand held as the ask arrived and carries a copy of it to the bunny; the egg leaves the
hand when the host answers that it was taken. Each step goes to every player, naming its bunny (`EventCue` 180, `coop/world/easter_sync`), and a joiner is told where the
bunny stands. A reply to an egg is spoken to a player within 15 m; on a host farther off no talk of it starts, since a talk stopped counts as heard out. Every player gets
the achievement at the goodbye. `[RD]`

The angry bunny (`superHolyShitAngryBunny_C`) flies at the living player nearest it and shoots there: the host serves it that player (`coop/creatures/served_player`, its
`GetPlayerPawn(0)` reads), measured from where the bunny is at each read. Its red lasers are each machine's own actors: only the host's fire, their hits go to the client
they strike, with no source since no client holds a copy (`coop/creatures/creature_hit`), and each first beam is shown on every client with its sound (`EventCue` 216 and
217, `coop/world/easter_laser_show`). `[RD]`

### The Hole Repair

The Hole Repair (`rozitalHole`) opens a room under the base, with a device, about thirty guards (`kavotia_C`) and the
Igetis. All of it is the host's: the room and the Igetis are world actors, the guards creatures, the device a prop, and a
joiner gets what stands with the host's other actors `[V]` (`hole_drill`). A guest's own save copy of the room is refused
(`coop/world/shared_births`).

`coop/world/hole_sync` carries the rest `[V]`. The guards hunt every player: a guard is handed the nearest living
guest within 50 m that it sees, ahead of it and with no wall between, and it lets go of a guest who hid, died or left ten
seconds after it last saw them `[?]`. Its gun hangs on its animated skeleton, which the host keeps posed even far from its
own view. A guard's shot is an instant: each guest fires a copy for the beam, whose own hit is refused, and the first guest
on the host's line, with no wall before them, takes the damage on their own machine. A shot the host's own body stopped
hurts no guest behind it `[?]`. A guest within 5 m of the Igetis calms it and its guards, as the host does. The Igetis's walk to the device is the host's montage, started on each copy; the
capsule it throws is the host's alone. The game ends the event once the host's screen has lost a calmed Igetis: it stays
while a living guest is within 100 m of it.

A guest who joins during the Igetis's walk is sent where the walk stands and plays it from there; beams that began before
it came are not shown `[?]`.

A player who walks into the controller's box opens the Hole for everyone: the host's box sees a guest's puppet, and a
guest's own controller, which the host's save brings a joiner, has its box refused `[?]`. In 0.9.0n the game looks for the
grate and the fence under keys no object of the level has: the fence stays, and the new grate is born at the map's origin.
A guest has the same grates as the host.

### The horde's saucer

The Halloween horde's alien summoner lands and mints a saucer (`ufoAlienDropper_C`): three hints, a blackout, then a power
that heals and a cure for bleeding, all of them player 0's in the game's own graph. It is a world actor of the host's
(`coop/world/alien_dropper_sync`): its graph runs on the host alone, each step goes to every player (`EventCue` 181), and a
guest's copy shows the step and helps that guest's player. A joiner is told whether it is down and whether its power is on,
and its own save load of a saucer is refused. A saucer the host's own save loads is told to every guest whose world is
ready, and a host whose last guest leaves keeps what it knows of it for the guest who joins again (by reading) `[?]`. The alien
zombies it drops are host-owned characters like any other. `[V]`
(`coop/dev/dropper_drill`: run, join; reds `dropper_red`, and `births_red=brings`). The drill's `return` leg, not yet
run, judges only that a guest who leaves before the power and comes back is healed by the standing steps `[?]`.

### The Rufus
A goose plush that breaks bears a hundred Rufus (`rufus_C`; the big `thiccfus_C` is its child) in a ring around it. The
break is the host's, asked for by a guest (`coop/props/container_break`), and the Rufus are creatures like the others:
born on the host, mirrored, their graph parked on a copy `[V]`. The game's Rufus knows player 0 alone. On the host, with a
guest connected, each goes for the nearest living player, or for the body it touches, and its reads are answered with
that player (`coop/creatures/rufus_hunt`, `coop/creatures/served_player`). The one it holds is the one it hurts: its
damage on a guest's body is sent to that guest (`coop/player/player_damage`), and it lets go when that guest is dead. One
that holds a guest who leaves ends `[?]`. `goose_drill`; reds `goose_red`, `break_request_off`, `mirror_brain_red`.
### Roaches

Roaches are not actors: they are mesh components of one world-anchored master, and their
simulation mutates shared props, eating food and destroying what it empties. A client running its
own would diverge the shared food, so the host runs it and clients mirror a paged snapshot
(`coop/creatures/roach_sync`). The game's `addRoach` adds none past 100 m of the local camera or
past the peer's own roach cap, so a client mirrors only the host's roaches within 95 m of it, up to
that cap. The snapshot carries each roach's rotation as well, since roaches walk walls and
ceilings, and a client walks its copies to each snapshot frame by frame rather than setting them
there (`coop/creatures/roach_glide`).
The host reads its roaches at the snapshot pace, four a second and slower past two and a half
pages, since nothing announces a roach's step, and reads nothing while no client is world-ready.
It sends per client: one whose reliable backlog is not clear is skipped, and gets the population
as it then is once the backlog clears, so old snapshots never queue behind one another `[?]`.
A full infestation (126 roaches, 15 pages) measured 2.3 KB/s on the reliable channel with no
failed send and no send behind a backlog `[V]` (`roach_drill` glide, `roach_drill_count` 128);
one page at four a second is 0.9 KB/s.

The one thing a client asks of the host is a roach's removal. A stomp or an eat stays the game's
own on the client, and it removes the roach through the master's `deleteRoach`, which the client
watches: at that body's entry it sends `RoachConsumed` with where the last snapshot had the roach,
and the host deletes its nearest roach within 2 m. Until the host has handled the ask its snapshots
still list the roach, so the client leaves that entry out while the host's count is unchanged, for
8 snapshots at most; a refused ask then brings the roach back with a rebuild
(`coop/creatures/roach_consume`, `roach_drill` stomp) `[?]`.
A crushed roach leaves a husk, a prop for 300 s, and that is the host's: the client's birth of it is
refused, the ask says the roach was crushed, and the host makes the husk where its own roach lies `[V]`.

A roach's burger look is the hungry player's own. The summon the host runs also re-rolls each
roach's mesh from the local food: below 15 a roach shows as a burger, with the chance 1 - food/15.
No look is sent; a client rolls its own copies' look from its own food, at the summoner's interval
and after each rebuild, so only a hungry player sees burgers and the roach under each is still the
host's `[V]` (`coop/creatures/roach_sync`).

### The kerfur

There are two robots. The regular one, the kerfus, is a corded prop with three radial actions: its
brain runs on the host alone, a client shows the host's state and drive, its verbs are asked of the
host, and one a client turns on follows that client (`coop/creatures/kerfus_lanes`). The prop's save record writes no
copy's on/off, search or energy: on a client the state from the host alone does, so a record that lands late switches
nothing `[V]`. Its wheel is an actor
of each machine's own: a hold of it is a hold of the kerfus, and one left behind is set back on its slot
(`coop/creatures/kerfus_wheel`; drill `kerfus_wheel_drill`). The colour picked for a coloured one
is the host's, as a coloured kerfur box's is (`coop/props/prop_act_kerfur_colour`)
`[V]` (`kerfur_colour_drill`); the game itself forgets it in a
pocket and in a save. The Kerfus haunting is the
host's too: a client's `kerfusPossessor_C` runs neither `possssss` (its timer's roll, which possesses every Kerfus and
may dig a murderfur) nor `manualSpawnMurderfur` (`coop/world/spawn_authority`; drill `coop/dev/possessor_drill`, red
`possessor_rows_off`). The host's walking murderfur crosses as a prop whose copy has its brain off
(`coop/creatures/family_prop`) and wears the host's shape, spike and its aim, light, theme and roll, each a look of its
row in `coop/creatures/npc_mirror_families` `[V]`. The grave it is buried in (`murderKerfuroDig_C`) is the host's: it
crosses with its step, a client's copy digs nothing by itself, and the kerfur and the dirt hole come out of the host's
alone (`coop/world/ambient_fixture_sync`, `coop/world/murderfur_grave`); a guest's shovel or rake asks the host to dig
it (`coop/props/scoop`) `[V]`. The host claims the kerfur into the drive
stream after each of its ticks (`coop/creatures/murderfur_host`), its hit on a guest is delivered to the guest
(`coop/player/player_damage`), and a guest's swing or shot at the copy damages the host's own `[V]`. It hunts any
player, not the host alone: whom is chosen on the host by sight, lost after ten looks without it below its third
shape, and taken over by a touch (`coop/creatures/murderfur_hunt`) `[V]`. The upgraded
one, the kerfur Omega, is a character with ten actions and is what follows.

It has two forms of two classes: the active robot, `kerfurOmega_C`, a character; and the
powered-off object, `prop_kerfurOmega_C`, a prop. Turning it off spawns the prop at the robot's
transform and destroys the character; turning it on does the reverse. Both run inside the
Blueprint, and the game gives the kerfur no stable identity: its key is
re-minted at random on every peer at every load. So the mod keeps one host-only kerfur id per
logical robot across both forms (`coop/creatures/kerfur_entity`). The rendered form is an
ordinary character or prop mirror at its own element id, and on a conversion the kerfur id is
rebound in place and the host broadcasts the one transition signal. Both verbs are Blueprint
self-calls the script-body gate sees on every route (`coop/creatures/kerfur_convert`): a client's
gate refuses its own turn-on or turn-off and asks the host, which runs the real verb, so a client
never converts a kerfur itself; the host's verb converges at its return on the successor actor
captured deterministically at its spawn through the gate's window
(`coop/creatures/kerfur_form_assembler`), and every client takes the new form from the broadcast.

The radial menu (follow, idle, patrol, fix the servers, get the reports, fix the transformers) is
relayed host-authoritatively (`coop/creatures/kerfur_command`): the host cancels the local
dispatch on both roles and re-runs the game's own verb with the kerfur serving the peer who asked
(`coop/creatures/served_player`), so its reads of the player answer that peer: follow follows it,
patrol circles it. A request waits while the host has no body for its sender, is refused when that body is out of an arm's reach of the Omega (the intent authority's reach, as a container act), and a verb the game
refuses changes nobody's service. Get the reports reads the asker's hand and destroys the disc it takes, so the press
carries the floppy disc the client holds, as its record, with the command (`coop/creatures/kerfur_command_wire`,
`coop/player/hand_carry`, with `coop/creatures/kerfur_disc_carry` giving it the floppy rule): the host builds a copy of that disc in the puppet's hand for the verb's one call,
the game's own verb reads and destroys it, and the host answers that the disc was taken, on which the client's own
machine destroys its disc if it is still the one it held at the press. The copy is never published. A disc the Omega
already holds is not carried, and a Wh disc is not carried either (the game's own hint answers); a press with no
disc gets the game's refusal hint, which the host routes to that client (`coop/requester_feedback`, the verb runs
inside the requester's scope). A command the host refuses before running it, or holds, is answered to its requester as
`KerfurCommandAnswer` (`coop/creatures/kerfur_command_answer`), worded there in the player's language. A player's pick, and a
drill's reflected call, are caught at one seat, the script gate's watch on the Omega's `actionName`
(`coop/creatures/kerfur_command_seat`): a client cancels a relayed
verb there and asks the host, the host hands the kerfur back to its own player there.

Take the object is one action for giving and taking back, and the host does both (`coop/creatures/kerfur_command_take`)
`[V]` (`kerfur_colour_drill` held). A guest's press on an Omega whose copy holds nothing drops the item in its hand by the game's own drop, and once
that item has its element id the guest asks the host, whose kerfur takes it by the game's own take. On a copy that holds
something the press asks for it back: the host's kerfur drops it and the object goes into the asker's hand
(`coop/props/hand_give`). Neither changes whom the kerfur serves, and the host's own press runs as the game runs it.
From a guest the host's kerfur takes only what a hand could have carried: a fixed piece, a part of another actor and a trash pile are
refused, since the game's take destroys the original.

At a join a save-loaded kerfur prop is adopted by class and
nearest pose once the load tail settles (`coop/creatures/kerfur_prop_adoption`), and a kerfur
that was off in the save but on by the time the joiner is ready has its stale off-prop retired by
an id the character's spawn carries (`coop/creatures/kerfur_reconcile`). The robot's thirty skins
are data-only subclasses, so the spawned class is the skin; the same bodies serve as player skins
on [players.md](players.md).

### The shrimp ritual's spawner

`NewBlueprint11_C`, a level fixture, is the host's. Every 10 s its tick checks five shrimp on fixed spots, the hour 0, that
the middle shrimp was not just rendered and that player 0 stands within 10 m of it; then it spawns `prop_argy` facing that
player and destroys the shrimp and itself. A client's tick is refused (`coop/world/spawn_authority`). At each client's
world-ready the host has it served the nearest player (`coop/world/argy_spawner`, `coop/creatures/served_player`): its read
of player 0 answers the nearest living player, the host or a guest, so a guest at the ritual sets it off as the host would
`[V]` (`coop/dev/argy_drill`), a dead host passed over `[?]`. The argy and the destroys cross on the prop lanes. The
test that the middle shrimp was not just rendered is the host's own view: the ritual can fire while a guest watches,
and a host looking at the shrimp holds a guest's ritual back. The spawner's `teleport_cue` is a flat sound, so it
sounds for the host alone `[?]`.

### The dingus

The dingus (`prop_dingus_C` and the three classes below it that share its graph, Maxwell among them) is a prop that plays
its music on its `ws1` component from its spawn until it is found. The find is its `touch`: it grants the finder's
achievement, deactivates the music and sets `isUsed`, and a grab and every action call it. It runs on the finder's machine
alone, and holding a dingus never runs it (the hand copy is a new object written by `loadData`, `isUsed` unchanged). A
copy born on another peer from a drop takes no record, the dingus being a food the food lane owns, so the others kept
hearing the music of a dingus someone had found `[?]`.

Each peer keeps a set of the keys found (a dingus is named by its save key, which it keeps through the inventory; at most
64). The script gate sees `touch` end on a dingus by name, on every peer. The host's own find adds the key and says
`DingusFound` (280) to every client; a client's find is asked of the host, `DingusReport` (281), and the host judges it
(the sender world-ready and alive, a budget of four at once and one in two seconds, the key not yet known, a live dingus
copy under it within 600 cm of the sender) before it makes the find its own, which is `DingusFound` to every client, the
finder included. A client asks only for a key its set does not hold. A refused report is counted by reason on the host
(no live copy, not a dingus, out of reach, no body, budget, known, not ready) and gets no answer, except the `known` one, which
sends the key back to the asker alone: the asker's own copy stays found and a forged report has no effect. A peer marks a copy under a key of the set found as `loadData` does (`isUsed`, the
music's volume and attenuation, its deactivation) and never calls `touch`, so no achievement is granted again: a dingus
found by one player is found for all, as in single player. The marking is made for a copy alive when the key is heard, for
a copy the host births (a drop, a load) when its birth is drained from the prop lane's birth list (a dingus the save
loaded found is a find nobody told of, and its key joins the set then), and for a copy a client binds, at its bind. A
joiner gets every key inside its snapshot (`coop/props/dingus_sync`, `ue_wrap/actors/dingus`) `[?]`. The set is the host's
stand-in for an element datum (MTA keeps it on the element and sends it whole at the join): the record lane carries no
dingus, and carving it out of the food claim would move a food class's ownership off the food lane. Not shared: a dingus
found while in a hand, and the hand mirror of a held found dingus.

What a player does with a found one is shared too (`coop/props/prop_act_dingus`, families 51 and 52 of `prop_act`). The switch of its music
is asked of the host, whose copy runs the game's own action, and the music, on or off and how loud, is the state every copy and a
joiner's takes. A petting runs on the presser's copy as in the game, and its sound is played on every other copy; what a dingus does past
enough of them stays the presser's. `dingus_drill=music`, red `dingus_red=music` `[?]`.

An Omega's outfit is its `drip`, the list_kerfurdrip rows it wears, which its `updateDrip` builds into meshes; the
equipItem of a held item adds a row and the equipment screen's `unequipItem` spawns the item back and removes it. Each
copy ran these alone, so a hat or the maid outfit one player put on was seen by nobody else (Ghezra/Multivoid#38). The
outfit is the host's: it sends the whole of it (`KerfurDressState`, 224 bytes inside the 228-byte reliable limit: up to eight rows of 1..26 printable characters, each ended by a NUL, back to back; the host counts and says once an outfit that does not pack and sends none, never a cut one) at every `updateDrip` of
an Omega that has an element and to a joiner for every Omega once the NPC connect broadcast has told the joiner's
copies by element id. No send follows an Omega's registration: no route of the game dresses an Omega before it registers
(`prop_kerfurOmega` carries a type, a sentient flag and a name, a drop copies only `sentient`, and `updateDrip` runs only from
`equipItem`, `unequipItem` and a save's load, which is before any client connects and is covered by the join's send). A client writes the rows to its copy with `updateDrip`, rebuilds the equipment list when the one
viewer captures that Omega, and keeps the word for a copy not bound yet until the NPC mirror binds. A client's put-on and
take-off are two families of `prop_act` (`coop/props/prop_act_omega`, entries of its family registry): watches on the
Omega's `playerUsedOn` and `upgradeTake` cancel the client's call and ask the host, which judges the row against the
game's own equip rules and, for a put-on, the hand lane's record of the hold. A granted put-on is replayed by the client
under prop_act's latch and committed once its copy wears the row and its hand lost the hold; the host then spends the hold
and writes the row. A granted take-off is applied by the host before it answers the grant (`unequipItem`, the item born on the host; one it cannot write is refused) and
the client replays nothing. A pat runs where it is picked; at its end a client asks the host (`KerfurDressIntent`, 4 bytes),
which plays the montage on its copy and sends the outfit with the pat flag to every other client, and the host's own pat
is sent to every client. A receiver plays the montage's `pat` section alone, with no meow and without the pat's own stop or count
(`coop/creatures/kerfur_dress_sync`, `ue_wrap/actors/kerfur_dress`). `[?]` (the rig proof of the put-on, the take-off, the
pat and the join is the drill's, `kdress_drill`; the forged asks and pats are `hostile_drill=kdress_ask`.)

### The basalt pillars

A dug hexagonal stone (`prop_hexpillar_C::digUp`) turns into a basalt pillar (`hexpillar_C`). A pillar grows for minutes by
random steps, to 20 m at most, and seeds more on the gravel and grass beside it. All of it is the host's
(`coop/world/hexpillar_sync`): a pillar is a listed world actor, so a client's game bears none, neither from a dug stone nor
from its save load, and the host's are mirrored with their tick off. The host's `upd` marks what it draws, and the pillars
that grew go in one `HexPillarGrow` a second; a new pillar's growth and a joiner's are in the birth blob. The pillars that
stood before the session are enrolled once, when the host's world has settled. A client's swing or shot at a pillar is a
`HitIntent`; the host judges the struck point to the pillar's body, within 300 cm of its mesh, since the origin is at its
foot and it grows to 20 m `[?]` (the drill's high step has not run). Every other damage to its copy is refused
(`coop/props/prop_damage_gate`), so an explosion only its own screen has does not end it. The host's break ends every copy,
without the break's sound and dust on a client. `[V]`
(`coop/dev/hexpillar_drill`, arms `play` and `join`; reds `hexpillar_red`, `births_red=host` and `births_red=brings`).

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a shared-world character: existence, pose, death | the host | a catch on the spawn, a pose batch, a destroy broadcast; a client's own births are refused (`shared_births`) |
| a stalker creature | the peer it rolled for | native on the owner, a display mirror elsewhere |
| the killer wisp's kill | the host detects, the victim dies | a grab message to the victim, the tear to all |
| the black orb's encounter and verdict | the host | its begin to all, a caught player's death to that player; the orb destroyed either way |
| the horde's saucer | the host | its steps sent; each player's own hints, heal and cure |
| the Easter event | the host | its bunnies mirrored, its steps sent; a client's talk and egg asked |
| the roach infestation | the host | a paged snapshot; a client's stomp is an intent |
| which player a Furfur haunts, its showing and vanishing | the host | told to the haunted client alone; a client's sighting is a request |
| the kerfur's identity across forms | the host | one id, rebound in place, one transition signal |
| the kerfur's conversions and commands | the host | a client's verb is a request the host performs |
| the colour of a coloured kerfur box and of the coloured Kerfus | the host | a client's pick is a request the host performs; the prop's state tells it |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `EntitySpawn`, `EntityDestroy` | the host to all | class, id, transform, scale, whether save-persisted; the id |
| `EntityPose` (stream) | the host to all | a pose batch of the characters that move, fair-share rotated; one at rest goes for a tenth of each second (`npc_pose_rest`) |
| `OwnerEntitySpawn`, `OwnerEntityPose`, `OwnerEntityDestroy` | the owner to all | a stalker's birth, pose and death |
| `WispGrab`, `WispTear`, `WispTouch`, `WispTouchAnswer` | the host to the victim; `WispTear` to all; the answer to the host | the grab and its delay; the tear to play on the mirror; a touching wisp's eid; whether its scene began |
| `OrbEvent` | the host to all; the host to the toucher | the orb's id and its encounter's begin; the orb's id and that it caught this player |
| `RoachState`, `RoachConsumed` | the host to all; a client to the host | a page of the infestation; a stomped or eaten roach, and whether it leaves a husk |
| `KerfurConvertRequest`, `KerfurConvert` | a client to the host; the host to all | a turn-on or turn-off to perform; the form transition with both ids, the form, the class and the pose |
| `KerfurCommand` | a client to the host | a radial verb with the sender's request number, which the host runs serving the sender; a get_reports' held disc, or the element id of an item handed over |
| `HexPillarGrow` | the host to all | the basalt pillars that grew, each by its id and its growth |
| `DingusReport` | a client to the host | the save key of a dingus the client's own `touch` found; the host judges the sender and the key |
| `DingusFound` | the host to all and to a joiner | a dingus's save key: it is found, so each peer marks its copies under it |
| `KerfurDressState`, `KerfurDressIntent` | the host to all; a client to the host | an Omega's whole outfit (up to eight rows), with a flag for a pat to show; a client's pat (the put-on and take-off ride `PropActRequest`) |
| `FurfurSeen`, `FurfurState` | a client to the host; the host to one client | a copy of a Furfur this client spotted, by its id; a Furfur that haunts that client shows at a place or vanishes |
| `KerfurCommandAnswer` | the host to the requester | the host's refusal of a command (busy, gone, murderous, out of reach, queue full, not an Omega, unavailable) or its wait for a body of the sender, as an enum the client words itself |
| `ErieCarry` | the host to the carrier | the element id of the Erie's drag in its puppet's hand, and whether the hold began or ended |
| `CreatureShow` | the host to all and to a joiner | a parked creature's id and one show of it: a sound or an effect at a place, a montage, an audio component's play or stop, a particle burst, a look `[V]`; an effect on a component, a sound heard everywhere, a particle's stop `[?]` |

## Late join

The host re-sends a spawn for every tracked character at the joiner's ready edge; the joiner
adopts the save-loaded twins by class and creates the rest. A kerfur prop is adopted by class
and pose after the load tail settles; a kerfur turned on during the window arrives as a character
whose spawn names the off-prop to retire. The roach infestation is re-sent as pages. A stalker
that another peer owns keeps announcing itself, so a joiner picks it up on its next keepalive. A
wisp in flight is transient and owes nothing. Every Omega's outfit is sent to the joiner at its ready edge.
A joiner's copies of the Furfur stay hidden, since no copy runs its own `move` or `appear`, until the host shows one that
haunts it; a showing that lands before its copy is held until the copy resolves.
A creature's running montage, looping sound and look are read from it and sent to the joiner behind its
spawn; on his side they wait for the mirror's bind, and a montage goes on from where the host's has come
to `[V]` (`show_drill`). What an Omega holds is one of its looks, shown once both the copy and the prop's mirror
are bound `[?]`. The Easter event's bunnies, eggs and gifts reach a joiner as world actors and props, then where the bunny
stands with its eggs and whether an eaten egg hid it; one who joins during the launch sees the bunny when it is born `[RD]`.

## Known limits

| Limit | Evidence |
|---|---|
| The Omega's kill and sit-on-the-ATV verbs are not synced; its outfit and pat are (`kerfur_dress_sync`) | `[V]` `coop/creatures/kerfur_command`, the verb table |
| The Omega's floppy state is not synced, so a relayed get-reports diverges on its result; its accessories likewise | `[V]` no lane under `coop/creatures` carries them |
| The Anomalous entities still each machine's own or the host's alone: the Killer Birch (`birch_C`, each machine's `birchSpawner_C` rolls on its own player's overlap) and the Nisse (`tomtenisse_C`, the Christmas tree's `woken`). The Puddle, Shadow Figura and Skerfuro are one player's own (they come for, or show to, the player who set them off) | `[V]` the fork's entity probe: a host spawn of each of the two reached no client |
| The cave spawner puts its creature away by day unless the host's screen has drawn it lately, or the player nearest the spawner is within 50 m of the spawner or 25 m of the creature. No guest's screen is asked, and only the player nearest the cave is measured, so it can go while another player, host included, farther from the cave, runs from it | `[RD]` `antibreatherSPawner_C`'s 10 s loop; `coop/world/cave_rock_sync` |
| The horde's saucer aims its missiles and its lightning at the host's player, and a guest sees no missile in flight. The Ariral ship it calls is a listed world actor since the flyby is, so a guest should see it; not tried | `[RD]` their graphs read camera 0, and `artilleryMissle_C` is no listed world actor; `[?]` the ship |
| The combat event: whether a guest's shots with its guns count on the host is not measured, and a plain `prop_funGun_C`, which is none of the event's, has no shot row: a class-or-below row for it would be every gun's. A guest that leaves holding one of the guns and comes back gets no second set; what becomes of that gun is not measured | `[?]` |
| A client hears the angry Easter bunny's lasers but not its gun, and is shown no bounce of a laser, though a bounced one can hurt it | `[RD]` `coop/world/easter_laser_show` |
| A client's ominous bunny does not turn to it, the hint of an egg being eaten shows on the host, and the gifts' sound on a client's talk is heard by that client alone | `[RD]` `coop/world/easter_sync`, `coop/props/prop_act_easter` |
| Only one stalker class is owned per peer so far | `[V]` `coop/creatures/owner_entity_sync`, the member table |
| A guest a Rufus holds is hurt and can still walk: the pull into its arms is not sent. No guest sees its "HIDE" text, or the blood and flesh sounds of its hold, which are its graph's. A copy stands upright on a slope: the mesh's turn is sent without its tilt. A dead Rufus's corpse (`rufusCorpse_C`) stands on the host alone | `[V]` `coop/creatures/rufus_hunt`; no lane carries the corpse |
| The conversion is detected by a poll, five times a second, not at the verb | `[V]` `coop/creatures/kerfur_convert`; the lane reads the result rather than the call, because a peer's own conversion has already happened by the time any watch of ours runs |
| Three ambient spawner families (bp7, the bush and the tick) are neither mirrored nor refused, so each peer grows its own | `[V]` they appear in no lane under `coop/creatures` and in no row of `coop/world/spawn_authority` |
| A walking mannequin stands still while the host, or any living client within 300 m of it, looks at it, and a client's look reaches the host a moment late, so it can slide on for that long. It goes for the nearest player within its range and keeps that player until it is lost (the player left, died, or is beyond the range), and the host's walker lands the hit, which runs on the victim's machine with its sound: the host refuses its own 2D copy of a hit on a peer. Its anger does not cross: a copy holds the host's `looking`, which reads false while the walker is angry | `[V]` `prop_wMannequin_C`'s tick and `timer_damage`; `coop/player/player_damage` (the hit relay and the sound hush), `coop/creatures/walker_target` (its target, and the walker served as that player: `coop/creatures/served_player`), `coop/creatures/walker_state_host`, `coop/creatures/walker_gaze_host` |
| A dirt hole's own end is each viewer's: past 10 minutes, one its viewer has not had on screen in the last second and is not within 50 m of goes for that viewer, and a client's copy can go while the host's stands. No hole's end crosses: each peer's copy ends by its own viewer, the host's included | `[V]` `susDirtHole_C`'s begin play; `coop/world/ambient_fixture_sync` |
| A client's sus hole roll can be lost: the host judges the point (100 to 500 m from the player's body, on grass by its own trace, at most 4 of that player's holes standing, a burst of 2 then one in 300 s) and a refusal costs that roll, the next being 300 to 600 s away. A drone's camera can be far from the body, so its roll is refused | the distance `[V]`, the rest `[?]`; `coop/world/spawner_roll_intent` |
| A client's forest drop can be lost: the host judges it only within 107 m of the player's body, a burst of 2 then one in 15 s (a crystal: one, then one in 600 s, past day 10, or day 20 for the exploding one), so a roll judged late at a join or made under a drone's camera far from the body is refused | the distance, the crystal's day and the late roll at a join `[V]`, the rest `[?]`; `coop/world/spawner_roll_intent` |
| A deer's dissolve is each viewer's: one a client walked up to is gone for that client and stands on the host until the host comes near. A walking tree halts and wanders by the host's view alone, so a client can watch one move | `[V]` `deer_C` and `walkingTree_C` read local player and render state; the deer mirror keeps its actor tick (`coop/creatures/npc_mirror_families`) and its pose drive refreshes the floor that tick reads `[?]` |
| The host's own camera coming near a deer ends it on the host, and that end crosses as any NPC end: the deer is gone for every peer, however far from the host | `[I]` read from the deer's tick and the NPC end lane; no run measured it (the drill ends a deer on the host with a direct dissolve, not by the host's camera) |

## Code map

| Concept | Files |
|---|---|
| host-owned characters | `coop/creatures/npc_sync`, `coop/creatures/creature_class`, `coop/world/shared_births`, `coop/cheats/birth_press`, `coop/creatures/npc_mirror`, `coop/creatures/npc_world_enum`, `coop/creatures/npc_adoption`, `coop/creatures/npc_pose_host.cpp`, `coop/creatures/npc_pose_rest`, `coop/creatures/npc_pose_drive.cpp` |
| the engine wrappers | `ue_wrap/actors/kerfur`, `ue_wrap/actors/wisp` |
| per-peer creatures | `coop/creatures/owner_entity_sync` |
| the killer wisp | `coop/creatures/wisp_attack_sync`, `coop/creatures/wisp_grab_hold`, `coop/creatures/wisp_tear_mirror` |
| the black orb | `coop/creatures/orb_authority`, `coop/player/puppet_identity` (its touch row); `harness/autotest/autotest_orb.cpp` (`orb_drill` `1`), `harness/autotest/autotest_orb_leave.cpp` (`orb_drill` `leave`) |
| roaches | `coop/creatures/roach_sync`, `roach_glide`, `roach_consume` |
| the kerfur | `coop/creatures/kerfur_entity`, `coop/creatures/kerfur_convert` with its host and client halves, `coop/creatures/kerfur_form_assembler`, `coop/creatures/kerfur_command`, `coop/creatures/kerfur_command_seat`, `coop/creatures/kerfur_command_answer`, `coop/creatures/kerfur_command_wire`, `coop/creatures/kerfur_disc_carry` (the floppy rule and the Omega's gates of the hand carry, `coop/player/hand_carry`), `coop/creatures/kerfur_held` (what an Omega copy holds), `coop/creatures/kerfur_command_take` (the give and the take-back), `coop/creatures/kerfur_prop_adoption`, `coop/creatures/kerfur_reconcile`, `coop/creatures/served_player`, `coop/creatures/kerfur_dress_sync` with `ue_wrap/actors/kerfur_dress`, `coop/props/prop_act_kerfur_colour` |
| the Hole Repair | `coop/world/hole_sync`; the guards' row in `coop/creatures/npc_mirror_families`; `coop/dev/hole_drill` with `hole_drill_arms` |
| the Arirals' reputation | `coop/world/arir_rep_sync`; `coop/dev/arir_rep_drill`, reds in `arir_rep_red` |
| the living Erie | `coop/creatures/npc_mirror_families` (its row), `coop/props/prop_act_erie`; a guest's carry in `coop/creatures/erie_carry`; its drags, chop and rises in `coop/world/world_actor_sync`; its refusal rows in `coop/world/spawn_authority`, its births in `coop/creatures/npc_world_enum`; `coop/dev/erie_drill` |
| the Easter event | `coop/world/easter_sync`, `coop/world/easter_laser_show`, `coop/props/prop_act_easter`; `ue_wrap/actors/ominous_bunny`, `ue_wrap/actors/red_laser`; its refusal rows in `coop/world/spawn_authority`; `coop/dev/easter_drill` |
| the basalt pillars | `coop/world/hexpillar_sync`; `ue_wrap/world/hexpillar`; `coop/dev/hexpillar_drill` |
| the shrimp ritual's spawner | `coop/world/argy_spawner`, `coop/creatures/served_player` (its nearest record); `coop/dev/argy_drill` |
| Wolfgang | `coop/creatures/npc_mirror_families` (its row); `coop/dev/wolfgang_drill` |
| the horde's saucer | `coop/world/alien_dropper_sync`; `ue_wrap/actors/alien_dropper`; `coop/dev/dropper_drill`, `coop/dev/dropper_red` |
| the Furfur | `coop/creatures/furfur_haunt`, `coop/creatures/furfur_sight`, `ue_wrap/actors/furfur`; `coop/dev/furfur_drill` |
| the dingus | `coop/props/dingus_sync` with `dingus_judge`; `ue_wrap/actors/dingus` |
| the kerfus | `coop/creatures/kerfus_lanes` with `kerfus_brain`, `kerfus_state`, `kerfus_intent` and `kerfus_follow`; `ue_wrap/actors/kerfus` |
| tests | `harness/autotest/autotest_kwisp_probe.cpp`, `harness/autotest/autotest_wisplane.cpp`, `coop/dev/wisp_drill` (the coloured wisps' copies and touches, both peers, `wisp_drill`), `coop/dev/kerfur_convert_drill` (an Omega, gamer or coloured kerfur turned off and on by a client and by the host, or by a host alone), `coop/dev/kerfur_colour_drill` (a guest sees the host's coloured kerfur and Omega: brain off, colour, looks, rejoin and end, `kerfur_colour_drill`, red arms `omega_red`) `[V]` and, as `=held`, what a kerfur holds on both peers, and as `=strike` a guest's blow at an Omega `[?]`, `coop/dev/kerfur_serve_drill` (a client's commands to the Omega run for that client), `coop/dev/kerfus_drill` (a kerfus a client turns on follows it), `coop/dev/kdress_drill` (an Omega's outfit and pat: put-on, take-off, pat, born and join), `coop/dev/hostile_drill_kdress` (forged Omega outfit asks and pats) and `coop/dev/births_drill` (who bears a creature, on the host and on a guest, both peers, `births_drill`) |
