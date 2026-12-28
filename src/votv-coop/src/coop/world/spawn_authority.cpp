// coop/world/spawn_authority.cpp -- see the header. The rows rest on these bytecode facts: the
// mushroom master arms one looping spawn timer at begin-play, and its spawn mints spawner children
// with a lifespan, so refused children are reaped by the engine independently of the refused event;
// the mushroom spawner's own looping timer materialises the food cap and self-destroys, and with
// spawn refused the lifespan reaps it; the yellow-wisp ticker spawns at a navmesh random-walk point,
// not around the player, and its product is host-mirrored, so the client must not run its own
// spawner; the sky-wisp ticker spawns the sky wisps at absolute map coordinates, so the host rolls
// and clients mirror through the birth catch and the variant allowlist; the roach master's
// summon and its three looping timer entries fire independently of its tick. The tick rows: the
// fossilhound ticker rolls in its tick, so refusing it stops the roll, and the product is host-mirrored
// (the insomniac's is each player's own, run on every peer: sdk_profile_names, kNpcAllowlist). The roach
// master's tick drives roach movement, the food-eat mutation and crush traces, which a client running
// it would diverge, so it and its summoner are refused while the roach sync drives the client
// population. The jellyfish path's spawn makes seven fish inside its graph, and the host's are
// mirrored through the spawn catch, so a client's own, its 18:00 roll's, is refused.

#include "coop/world/spawn_authority.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/hole_red.h"  // [dev] reds `throw`, `box`
#include "coop/creatures/furfur_sight.h"  // OwnsDisappear
#include "coop/net/session.h"
#include "coop/world/world_actor_sync.h"  // a mirrors-only row: whether the actor is a mirror
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>

namespace coop::spawn_authority {
namespace {

namespace SG = ue_wrap::script_gate;

std::atomic<coop::net::Session*> g_session{nullptr};

// The facts rows: the body a client must not run, named by its class and its function. The function
// is spelled as the live header dump spells it; names compare without case.
UE_FACT_FN(kRowSpawnMushroomMaster, "spawn_authority", L"mushroomMaster_C", L"Spawn", Declared);
UE_FACT_FN(kRowSpawnMushroomSpawner, "spawn_authority", L"mushroomSpawner_C", L"Spawn", Declared);
UE_FACT_FN(kRowReceiveTickTickerYellowWispSpawner, "spawn_authority", L"ticker_yellowWispSpawner_C",
           L"ReceiveTick", Declared);
UE_FACT_FN(kRowReceiveTickTickerWispSpawner, "spawn_authority", L"ticker_wispSpawner_C", L"ReceiveTick",
           Declared);
UE_FACT_FN(kRowReceiveTickTickerEgSpawner, "spawn_authority", L"ticker_egSpawner_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSpawnJellyfishPath, "spawn_authority", L"jellyfishPath_C", L"spawn", Declared);
UE_FACT_FN(kRowSummonRoachCockroachMaster, "spawn_authority", L"cockroachMaster_C", L"summonRoach", Declared);
UE_FACT_FN(kRowAddRoachTimerCockroachMaster, "spawn_authority", L"cockroachMaster_C", L"addRoachTimer",
           Declared);
UE_FACT_FN(kRowSpawnNestTimerCockroachMaster, "spawn_authority", L"cockroachMaster_C", L"spawnNestTimer",
           Declared);
UE_FACT_FN(kRowCustomEventCockroachMaster, "spawn_authority", L"cockroachMaster_C", L"CustomEvent", Declared);
UE_FACT_FN(kRowReceiveTickTickerFossilhoundSpawner, "spawn_authority", L"ticker_fossilhoundSpawner_C",
           L"ReceiveTick", Declared);
UE_FACT_FN(kRowReceiveTickCockroachMaster, "spawn_authority", L"cockroachMaster_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowReceiveTickTickerRoachSummoner, "spawn_authority", L"ticker_roachSummoner_C", L"ReceiveTick",
           Declared);
UE_FACT_FN(kRowReceiveBeginPlayVentCrawler, "spawn_authority", L"ventCrawler_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowBoxBeginOverlapVentCrawler, "spawn_authority", L"ventCrawler_C",
           L"BndEvt__ventCrawler_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowReceiveBeginPlayGrayTest, "spawn_authority", L"grayTest_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowSphereBeginOverlapGrayTest, "spawn_authority", L"grayTest_C",
           L"BndEvt__grayTest_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowDeacCamsGrayTest, "spawn_authority", L"grayTest_C", L"deacCams", Declared);
UE_FACT_FN(kRowDisableCamsGrayTest, "spawn_authority", L"grayTest_C", L"disableCams", Declared);
UE_FACT_FN(kRowReceiveBeginPlayEg, "spawn_authority", L"eg_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowReceiveTickEg, "spawn_authority", L"eg_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowOnLandedEg, "spawn_authority", L"eg_C", L"OnLanded", Declared);
UE_FACT_FN(kRowRetrieveEg, "spawn_authority", L"eg_C", L"retrieve", Declared);
UE_FACT_FN(kRowReceiveBeginPlayTentacleBall, "spawn_authority", L"tentacleBall_C", L"ReceiveBeginPlay",
           Declared);
UE_FACT_FN(kRowReceiveTickTentacleBall, "spawn_authority", L"tentacleBall_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowMoveTentacleBall, "spawn_authority", L"tentacleBall_C", L"move", Declared);
UE_FACT_FN(kRowSphereHitTentacleBall, "spawn_authority", L"tentacleBall_C",
           L"BndEvt__tentacleBall_Sphere_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowSpawnUfoSuperFog, "spawn_authority", L"superFog_C", L"spawnUfo", Declared);
UE_FACT_FN(kRowBeginGrayEventController, "spawn_authority", L"grayEventController_C", L"begin", Declared);
UE_FACT_FN(kRowTurnedonGrayEventController, "spawn_authority", L"grayEventController_C", L"turnedon", Declared);
UE_FACT_FN(kRowSpawnGrayEventController, "spawn_authority", L"grayEventController_C", L"spawn", Declared);
UE_FACT_FN(kRowTriggerboxOverlapGrayEventController, "spawn_authority", L"grayEventController_C",
           L"BndEvt__grayEventController_triggerbox_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowRunTriggerTentacleBallsFollower, "spawn_authority", L"tentacleBallsFollower_C", L"runTrigger",
           Declared);
UE_FACT_FN(kRowReceiveTickTentacleBallsFollower, "spawn_authority", L"tentacleBallsFollower_C", L"ReceiveTick",
           Declared);
UE_FACT_FN(kRowReceiveBeginPlaySuperEgger, "spawn_authority", L"superEgger_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowSpwnSuperEgger, "spawn_authority", L"superEgger_C", L"spwn", Declared);
UE_FACT_FN(kRowCustomEvent5Gamemode, "spawn_authority", L"mainGamemode_C", L"CustomEvent_5", Declared);
UE_FACT_FN(kRowReceiveTickTickerDeerSpawner, "spawn_authority", L"ticker_deerSpawner_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowReceiveTickTickerTreeSpawner, "spawn_authority", L"ticker_treeSpawner_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowReceiveTickTickerHexahiveSpawner, "spawn_authority", L"ticker_hexahiveSpawner_C", L"ReceiveTick",
           Declared);
UE_FACT_FN(kRowSpawnTickerBeehiveSpawner, "spawn_authority", L"ticker_beehiveSpawner_C", L"spawn", Declared);
UE_FACT_FN(kRowReceiveTickTickerMannequinSpawner, "spawn_authority", L"ticker_mannequinSpawner_C", L"ReceiveTick",
           Declared);
UE_FACT_FN(kRowSpawnBushTickerBushSpawning, "spawn_authority", L"ticker_bushSpawning_C", L"spawnBush", Declared);
UE_FACT_FN(kRowSphereHitMushroomSpore, "spawn_authority", L"mushroomSpore_C",
           L"BndEvt__mushroomSpore_Sphere_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowTrySpawnHerbOutsideChurch, "spawn_authority", L"outsideChurch_C", L"trySpawnHerb", Declared);
UE_FACT_FN(kRowFireLightningOutsideChurch, "spawn_authority", L"outsideChurch_C", L"fireLightningAtPlayer", Declared);
UE_FACT_FN(kRowLightningStrikeOutsideChurch, "spawn_authority", L"outsideChurch_C", L"lightningStrike", Declared);
UE_FACT_FN(kRowBeginPlayFakeRadarWalker, "spawn_authority", L"fakeRadarWalker_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowBeginPlayAlienJump, "spawn_authority", L"alienJump_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowBoxAlienJump, "spawn_authority", L"alienJump_C",
           L"BndEvt__hillRollerSpawner_Box_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFadeEndArirShip, "spawn_authority", L"arirShipAppear_C", L"a__FinishedFunc", Declared);
UE_FACT_FN(kRowReceiveTickBlackballSpawner, "spawn_authority", L"blackballSpawner_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowUfoBallGamemode, "spawn_authority", L"mainGamemode_C", L"ufo_ball", Declared);
UE_FACT_FN(kRowUfoBooGamemode, "spawn_authority", L"mainGamemode_C", L"ufo_boo", Declared);
UE_FACT_FN(kRowUfoPillGamemode, "spawn_authority", L"mainGamemode_C", L"ufo_pill", Declared);
UE_FACT_FN(kRowUfoJoelGamemode, "spawn_authority", L"mainGamemode_C", L"ufo_joel", Declared);
UE_FACT_FN(kRowUfoMidasGamemode, "spawn_authority", L"mainGamemode_C", L"ufo_midas", Declared);
UE_FACT_FN(kRowTickerBodyGamemode, "spawn_authority", L"mainGamemode_C", L"tickerBody", Declared);
UE_FACT_FN(kRowTickerLockerhead, "spawn_authority", L"mainGamemode_C", L"ticker_lockerhead", Declared);
UE_FACT_FN(kRowTickerFunguyGamemode, "spawn_authority", L"mainGamemode_C", L"tickerFunguy", Declared);
UE_FACT_FN(kRowGenImpostorPropsMaster, "spawn_authority", L"impostorPropsMaster_C", L"gen", Declared);
UE_FACT_FN(kRowMicrowaveWendSkull, "spawn_authority", L"prop_wendSkull_C", L"microwave", Declared);
UE_FACT_FN(kRowAttemptExplodePuffball, "spawn_authority", L"prop_puffballMature_C", L"attemptExplode", Declared);
UE_FACT_FN(kRowBeginPlayTvSpawner, "spawn_authority", L"prop_tvSpawner_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowBeginPlayPuffBurst, "spawn_authority", L"puffballExplosion_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowBeginPlayLaser, "spawn_authority", L"doohickeyLazer_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowBeginPlayFireball, "spawn_authority", L"fireball_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowSpawnTotemWendussy, "spawn_authority", L"wendussy_C", L"spawnTotem", Declared);
UE_FACT_FN(kRowDisappearWendussy, "spawn_authority", L"wendussy_C", L"disappear", Declared);
UE_FACT_FN(kRowGhostcarBox, "spawn_authority", L"ghostcarSpawner_C",
           L"BndEvt__ghostcarSpawner_spawn_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFiretankBoxParts, "spawn_authority", L"firetankDeploy_C", L"spawnParts", Declared);
UE_FACT_FN(kRowFiretankUpdate, "spawn_authority", L"firetank_C", L"Update", Declared);
UE_FACT_FN(kRowFiretankMoveTo, "spawn_authority", L"firetank_C", L"moveTo", Declared);
UE_FACT_FN(kRowFiretankSense, "spawn_authority", L"firetank_C", L"senseUpdate", Declared);
UE_FACT_FN(kRowFiretankSensePawn, "spawn_authority", L"firetank_C", L"sensePawn", Declared);
UE_FACT_FN(kRowFiretankFire, "spawn_authority", L"firetank_C", L"fire", Declared);
UE_FACT_FN(kRowFiretankSeeBegin, "spawn_authority", L"firetank_C",
           L"BndEvt__testTank_seeZone_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFiretankSeeEnd, "spawn_authority", L"firetank_C",
           L"BndEvt__testTank_seeZone_K2Node_ComponentBoundEvent_2_ComponentEndOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFiretankCube, "spawn_authority", L"firetank_C",
           L"BndEvt__firetank_Cube_K2Node_ComponentBoundEvent_5_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFiretankRam, "spawn_authority", L"firetank_C",
           L"BndEvt__testTank_Cube1_K2Node_ComponentBoundEvent_3_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowFiretankBackoff, "spawn_authority", L"firetank_C",
           L"BndEvt__testTank_backoffCollide_K2Node_ComponentBoundEvent_1_ComponentHitSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowRunCookier, "spawn_authority", L"cookier_C", L"Run", Declared);
UE_FACT_FN(kRowRunTriggerCookier, "spawn_authority", L"cookier_C", L"runTrigger", Declared);
UE_FACT_FN(kRowNearIgetis, "spawn_authority", L"igetis_C",
           L"BndEvt__igetis_Sphere1_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowThrowIgetis, "spawn_authority", L"igetis_C", L"throw", Declared);
// The Hole's controller stands in the host's save, so a joiner brings one of its own, whose box would bear a second Hole.
UE_FACT_FN(kRowBoxHole, "spawn_authority", L"event_bottomHoleController_C",
           L"BndEvt__event_bottomHoleController_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
// The Kerfus haunting: kerfusPossessor_C's 1800-2000 s timer calls possssss, which possesses every Kerfus and may dig a
// murderfur (murderKerfuroDig_C), and manualSpawnMurderfur digs one. A client's master rolled its own possessions, which
// its Kerfus refuse there (coop/creatures/kerfus_brain), and dug its own murderfurs. The host's master rolls them; the
// Skerfuro walk (kerfuroTimer) is each player's own by design and stays.
UE_FACT_FN(kRowPossessAllKerfus, "spawn_authority", L"kerfusPossessor_C", L"possssss", Declared);
UE_FACT_FN(kRowManualMurderfur, "spawn_authority", L"kerfusPossessor_C", L"manualSpawnMurderfur", Declared);
// The Easter event: the zone counts the carrots in the well and ends them, the egg places and the bunny lay props, and the
// angry bunny's shot timer runs on every copy. The host's do all of it; a client's bunny shows the host's steps
// (coop/world/easter_sync).
UE_FACT_FN(kRowEasterZoneTick, "spawn_authority", L"easterZone_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowEasterEggLaid, "spawn_authority", L"easterEggSpawn_C", L"spawnEgg", Declared);
UE_FACT_FN(kRowBunnyThrow, "spawn_authority", L"ominousBunny_C", L"throwItems", Declared);
UE_FACT_FN(kRowAngryBunnyLasers, "spawn_authority", L"superHolyShitAngryBunny_C", L"fireLasers", Declared);
UE_FACT_FN(kRowTardisSphere,"spawn_authority", L"tardis_C",
           L"BndEvt__tardis_Sphere_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowSpawnGoreSlithersSpawner, "spawn_authority", L"goreSlithersSpawner_C", L"spawn", Declared);
// An Erie hold's begin play (the evil and the good one inherit it) enters the ubergraph, which runs the prop's own begin
// play and waits a frame; the graph entered again at the wait's end mints the Erie. A client runs the first, so its copy is
// a whole prop, and is refused the second alone: the wait is spent by then, so nothing is left pending.
UE_FACT_FN(kRowErieHoldGraph, "spawn_authority", L"prop_erieHold_C", L"ExecuteUbergraph_prop_erieHold", Declared);
constexpr int32_t kEntryErieHoldMint = 15;   // the wait's end
UE_FACT_FN(kRowErieZoneTick, "spawn_authority", L"erieZone_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowErieRiseDone, "spawn_authority", L"erieRise_C", L"OnCompleted_7485A2DE4EC0D8B801273ABF7396B39B", Declared);
UE_FACT_FN(kRowErieRiseNotify, "spawn_authority", L"erieRise_C", L"OnNotifyBegin_7485A2DE4EC0D8B801273ABF7396B39B", Declared);
UE_FACT_FN(kRowEriePlushTurn, "spawn_authority", L"prop_eriePlush_C", L"fuck", Declared);
// The shrimp ritual's spawner checks its shrimp against player 0 and spawns prop_argy, destroying them: a client's
// tick spawned its own (coop/world/argy_spawner serves the host's the nearest player).
UE_FACT_FN(kRowTickArgySpawner, "spawn_authority", L"NewBlueprint11_C", L"ReceiveTick", Declared);
// The level's own rolls over what every peer shares, the host's: a client's run would be a second roll, and a prop it bore
// would reach nobody. The two rune places turn a rock that enters their box into a rune. The two arg places join what lies
// at them into one prop: twelve shrimps at a blast, and a ring of six. The Christmas tree bears gifts and fills boots, the
// sugarcane grower plants, and the altar puts a mound at 3 am.
UE_FACT_FN(kRowAirRune, "spawn_authority", L"airRuneBox_C",
           L"BndEvt__airRuneBox_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowWaterRune, "spawn_authority", L"waterRuneTrigger_C",
           L"BndEvt__waterRuneTrigger_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowArgCheck, "spawn_authority", L"argc_spawn_C", L"check", Declared);
UE_FACT_FN(kRowArgWhBegin, "spawn_authority", L"arg_whspawn_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowTreeGifts, "spawn_authority", L"prop_xmastree_C", L"spawnGifts", Declared);
UE_FACT_FN(kRowTreeBoots, "spawn_authority", L"prop_xmastree_C", L"fillBoots", Declared);
UE_FACT_FN(kRowSugarcane, "spawn_authority", L"sugarcaneGrower_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowAltarMound, "spawn_authority", L"furfurAltarSpawner_C", L"ReceiveTick", Declared);
// The prop that flies at a player: the host rolls it, around one player it picks (coop/world/spooker_sync).
UE_FACT_FN(kRowSpooker, "spawn_authority", L"spooker_C", L"launch", Declared);

// One row: the facts row a client must not run, and the tag its refusal log carries. A mirrorsOnly row is refused only
// for the host's copy, and a client's own actor runs it. A row on an ubergraph names the one entry it refuses; every
// other entry of that graph runs.
struct Row {
    const ue_wrap::facts::Function* row;
    const char* tag;
    bool mirrorsOnly = false;
    int32_t entry = -1;   // -1: every call of the body
};
constexpr Row kRows[] = {
    {&kRowSpawnMushroomMaster,            "mushroomMaster.Spawn"},
    {&kRowSpawnMushroomSpawner,           "mushroomSpawner.Spawn"},
    // A late-game class: keyed by name, the watch holds from the class's first body, whenever it loads.
    {&kRowReceiveTickTickerYellowWispSpawner, "yellowWispSpawner.ReceiveTick"},
    // Sky wisps: world-anchored, so the host rolls; the birth catch and the variant
    // allowlist mirror the products.
    {&kRowReceiveTickTickerWispSpawner,   "wispSpawner.ReceiveTick"},
    // The night-egg ticker: the same world-anchored shape -- its tick re-arms a 60-300 s
    // interval and rolls a weighted night spawn of one eg_C at random absolute map coordinates,
    // writing gamemode->eg (ticker_egSpawner_C UG:6-44). The host rolls, the catch mirrors the
    // egg; a client's own tick would mint a second, unsynced egg.
    {&kRowReceiveTickTickerEgSpawner,     "egSpawner.ReceiveTick"},
    // The space jellyfish: the host's run is mirrored through the spawn catch.
    {&kRowSpawnJellyfishPath,             "jellyfishPath.spawn"},
    // The roach sim's entries: the ticker's cross-object call and the three looping timer
    // delegates. The roach sync drives the client population instead.
    {&kRowSummonRoachCockroachMaster,     "cockroachMaster.summonRoach"},
    {&kRowAddRoachTimerCockroachMaster,   "cockroachMaster.addRoachTimer"},
    {&kRowSpawnNestTimerCockroachMaster,  "cockroachMaster.spawnNestTimer"},
    {&kRowCustomEventCockroachMaster,     "cockroachMaster.CustomEvent"},
    // The ticks.
    {&kRowReceiveTickTickerFossilhoundSpawner, "fossilhoundSpawner.ReceiveTick"},
    {&kRowReceiveTickCockroachMaster,     "cockroachMaster.ReceiveTick"},
    {&kRowReceiveTickTickerRoachSummoner, "roachSummoner.ReceiveTick"},

    // The story-event creatures: on a client every instance is a host mirror -- the local spawn
    // paths are suppressed through the allowlist or refused below -- so their gameplay entries
    // are refused class-wide; the eventer's own verbs are event_fire_sync's. The AnimBP and the
    // host's pose stream stay; what a ball's and a gray's refused BeginPlay also set up
    // (the mesh on its spring arm, the chatter, the hum) their rows in npc_mirror_families do. The crawler's
    // steps, vent break and burst, vent swing and door power are coop/world/vent_crawler_sync's.
    // ventCrawler_C: the whole scene is the BeginPlay body -- it binds the prop_vent_C ref,
    // plays the moveTL timeline (which itself SetActorLocations the crawl), arms the vent-bang
    // and footstep events, and ends in the door writes, the setEvent flag and K2_DestroyActor
    // (ventCrawler_C UG @2669). The box overlap is the end-of-crawl contact: a client pawn
    // touching the mirror must not open the doors locally (@2363).
    {&kRowReceiveBeginPlayVentCrawler,    "ventCrawler.ReceiveBeginPlay"},
    {&kRowBoxBeginOverlapVentCrawler,     "ventCrawler.BoxBeginOverlap"},
    // grayTest_C: BeginPlay re-attaches the mesh, waits a second and starts the wander MoveTo
    // (@1117); the 3 s loops arm from gatherTeam and step. The sphere overlap is the player
    // catch: on a mainPlayer touch it calls grayController->despawn() (@1508). disableCams is the
    // timer entry that calls deacCams (@1620), which deactivates the client's cameras, rdrone and kerfur.
    {&kRowReceiveBeginPlayGrayTest,       "grayTest.ReceiveBeginPlay"},
    {&kRowSphereBeginOverlapGrayTest,     "grayTest.SphereBeginOverlap"},
    {&kRowDeacCamsGrayTest,               "grayTest.deacCams"},
    {&kRowDisableCamsGrayTest,            "grayTest.disableCams"},
    // eg_C: BeginPlay arms the wander (@1466); the tick bobs the mesh and calls retrieve() once
    // player 0's camera is within 5000 (@15) -- refusing it costs the bob, while letting it run
    // lets a client egg leave on its own. retrieve() is the fly-away despawn whose Delay loop
    // writes rendered and setEvent (@1024, @1476). OnLanded arms check and a 10-300 s
    // retrieve (@1869).
    {&kRowReceiveBeginPlayEg,             "eg.ReceiveBeginPlay"},
    {&kRowReceiveTickEg,                  "eg.ReceiveTick"},
    {&kRowOnLandedEg,                     "eg.OnLanded"},
    {&kRowRetrieveEg,                     "eg.retrieve"},
    // tentacleBall_C: BeginPlay resolves the anim instance, starts Timeline_0 and the ambient
    // loop, and arms the 15-30 s timer and the first move (@7603). The tick is the brain:
    // proximity scans, the pindown/chase decision, the stare updates (@8872). move() is the
    // MoveTo verb it reaches (@10046); the sphere hit is the melee contact (@10314). The
    // montage-notify talk/light callbacks and step() stay -- sound and light presentation.
    {&kRowReceiveBeginPlayTentacleBall,   "tentacleBall.ReceiveBeginPlay"},
    {&kRowReceiveTickTentacleBall,        "tentacleBall.ReceiveTick"},
    {&kRowMoveTentacleBall,               "tentacleBall.move"},
    {&kRowSphereHitTentacleBall,          "tentacleBall.SphereHit"},
    // superFog_C: a client runs its own fog while the host's stands (coop/world/weather_fog); its spawnUfo mints the
    // Thunder Wisp, which is the host's and crosses as a world-actor mirror.
    {&kRowSpawnUfoSuperFog,               "superFog.spawnUfo"},

    // The event spawners themselves: a client's copies must never mint children. The bodies that
    // hold the spawns are refused whole, so their other writes are refused with them; the creature
    // birth rule (coop/world/shared_births) stands behind.
    // grayEventController_C (level-placed on both sides): spawn() is the only body with the
    // grayTest BeginDeferred (@2617, the marker loop) -- it also plays the Audio, writes
    // isRaining=false and runs the deac-cams SphereOverlap. begin() (@3064) is the eventer's
    // entry -- the player punch, the transformer break, the car zap -- and turnedon (@3388)
    // and the triggerbox overlap (@3309) are its local activations.
    {&kRowBeginGrayEventController,       "grayEventController.begin"},
    {&kRowTurnedonGrayEventController,    "grayEventController.turnedon"},
    {&kRowSpawnGrayEventController,       "grayEventController.spawn"},
    {&kRowTriggerboxOverlapGrayEventController, "grayEventController.triggerboxOverlap"},
    // tentacleBallsFollower_C (level-placed on both sides): runTrigger is the five-ball spawn
    // loop plus the setBuddies pass and the cleanup timers (@3432). The tick moves the follow
    // marker along the spline and writes setEvent at the resume and end points (@2012); the
    // client's copy has an empty balls array and nothing to guide.
    {&kRowRunTriggerTentacleBallsFollower,  "tentacleBallsFollower.runTrigger"},
    {&kRowReceiveTickTentacleBallsFollower, "tentacleBallsFollower.ReceiveTick"},
    // superEgger_C: a client's copy is a world-actor mirror, but FinishSpawning runs its
    // BeginPlay, which builds the spawn grid and chains spwn() -- the only body with the eg_C
    // BeginDeferred (@1399, @1316). Refusing both keeps the mirror a husk.
    {&kRowReceiveBeginPlaySuperEgger,     "superEgger.ReceiveBeginPlay"},
    {&kRowSpwnSuperEgger,                 "superEgger.spwn"},
    // mainGamemode_C: the night roll. CustomEvent_5 is a one-shot timer's body, and the body is the roll AND its
    // own re-arm (eleven blocks of the graph: the 3 % night roll that mints a Geom Octa or a night egg, and the next
    // 120-300 s timer), so a client's timer simply ends here. The host rolls and the birth catch mirrors the
    // Octa and the egg; the level-placed egg roller is already a row above.
    {&kRowCustomEvent5Gamemode,           "gamemode.CustomEvent_5"},
    // The ambient UFOs: five timers of the gamemode, each a body that rolls, mints its UFO (or runs the Midas UFO)
    // and re-arms itself, so a client's timers end here. The host's UFOs cross on the world-actor lane and its Midas
    // run as a UfoEvent (coop/world/ufo_sync).
    {&kRowUfoBallGamemode,                "gamemode.ufo_ball"},
    {&kRowUfoBooGamemode,                 "gamemode.ufo_boo"},
    {&kRowUfoPillGamemode,                "gamemode.ufo_pill"},
    {&kRowUfoJoelGamemode,                "gamemode.ufo_joel"},
    {&kRowUfoMidasGamemode,               "gamemode.ufo_midas"},
    // The Body and the Mushroom Duende: two more timers of the gamemode, each rolling a random map point, minting there
    // and re-arming itself. The host's cross by the spawn catch.
    {&kRowTickerBodyGamemode,             "gamemode.tickerBody"},
    {&kRowTickerFunguyGamemode,           "gamemode.tickerFunguy"},
    // The Mimic: the level's impostor master mints a prop_impostor_C at a random map point on its looping timer's
    // handler. The host's crosses as a prop.
    {&kRowGenImpostorPropsMaster,         "impostorPropsMaster.gen"},
    // The wend skull's `microwave` rolls its ignite, whose wendigo and ten cross on the world-actor lane (its ignite is the fire
    // lane's). A mature puffball rolls its own burst on a timer (attemptExplode), and its burst's begin play throws spores; the
    // host's burst and spores cross on the world-actor lane, so a client's copy rolls and throws none.
    {&kRowMicrowaveWendSkull,             "wendSkull.microwave"},
    {&kRowAttemptExplodePuffball,         "puffballMature.attemptExplode"},
    {&kRowBeginPlayPuffBurst,             "puffballExplosion.ReceiveBeginPlay"},
    // The TV spawner's begin play rolls one of two TVs, makes it a frame later and ends the spawner: the host's TV and the
    // spawner's end cross as props, so a client's copy rolls none.
    {&kRowBeginPlayTvSpawner,             "tvSpawner.ReceiveBeginPlay"},
    // The host's minted bodies are inert on a client's mirror where they act on the shared world. A dodecahedron's laser
    // shoots at its begin play and every 0.05 s after: it damages whatever it hits, pushes physics bodies and bounces
    // itself. A wendussy mints a totem every 30 s (spawnTotem), which crosses from the host; its showing and its vanishing
    // (disappear) are coop/creatures/furfur_haunt's and furfur_sight's, and this row refuses the vanishing only while that
    // lane's own watch is not made. A wasp swarm only chases and stings player 0, the local player, and the dreamer and
    // spore bodies hold no other world effect, so they run. The toilet's wendussy is a client's own and leaves by disappear, so only a mirror is refused
    // that one.
    {&kRowBeginPlayLaser,                 "doohickeyLazer.ReceiveBeginPlay"},
    // A fireball flies from its begin play (its physics sphere takes the Velocity) and blasts at what its tick strikes: the host's
    // crosses on the world-actor lane and its blast with the explosion capture, so a client's copy, a mirror or the shooter's
    // own held one, flies and blasts none.
    {&kRowBeginPlayFireball,              "fireball.ReceiveBeginPlay"},
    {&kRowSpawnTotemWendussy,             "wendussy.spawnTotem"},
    {&kRowDisappearWendussy,              "wendussy.disappear", /*mirrorsOnly=*/true},
    // The ghost car's box mints a car, once, at anything that enters it in its hour: a client's would be a second car beside the
    // host's, which crosses as a keyed prop. Its hit is coop/player/player_damage's.
    {&kRowGhostcarBox,                    "ghostcarSpawner.box"},
    // The Firetank and its box (coop/creatures/firetank_sync). The box's spawnParts bears its parts and the Firetank, and
    // the host's cross. A copy's begin play builds its wheels and arms its timers, whose bodies are refused: Update and
    // moveTo drive it, senseUpdate, sensePawn and both sight overlaps find its target, fire lights its flame, and the
    // three overlaps and hits shove and damage what it meets. Its engine's start, its speech and its rattle stay.
    {&kRowFiretankBoxParts,               "firetankDeploy.spawnParts"},
    {&kRowFiretankUpdate,                 "firetank.Update"},
    {&kRowFiretankMoveTo,                 "firetank.moveTo"},
    {&kRowFiretankSense,                  "firetank.senseUpdate"},
    {&kRowFiretankSensePawn,              "firetank.sensePawn"},
    {&kRowFiretankFire,                   "firetank.fire"},
    {&kRowFiretankSeeBegin,               "firetank.seeZoneBegin"},
    {&kRowFiretankSeeEnd,                 "firetank.seeZoneEnd"},
    {&kRowFiretankCube,                   "firetank.cube"},
    {&kRowFiretankRam,                    "firetank.ram"},
    {&kRowFiretankBackoff,                "firetank.backoff"},
    // A save taken in the Cookier's walk runs it on at its load: a joiner's own Cookier would walk beside the host's copy
    // (coop/world/cookier_sync).
    {&kRowRunCookier,                     "cookier.run"},
    {&kRowRunTriggerCookier,              "cookier.runTrigger"},
    {&kRowPossessAllKerfus,               "kerfusPossessor.possssss"},
    {&kRowManualMurderfur,                "kerfusPossessor.manualSpawnMurderfur"},
    {&kRowEasterZoneTick,                 "easter.zoneTick"},
    {&kRowEasterEggLaid,                  "easter.spawnEgg"},
    {&kRowBunnyThrow,                     "easter.throwItems"},
    {&kRowAngryBunnyLasers,               "easter.fireLasers"},
    // The TARDIS leaves 10 s after anything enters its sphere: a client's copy leaves at the host's word
    // (coop/world/screen_visit_sync).
    {&kRowTardisSphere,                   "tardis.sphere"},
    // The lantern prank's radar blip: its begin play arms a timer that jumps it at random and ends it by this machine's
    // camera. The host's blip crosses on the world-actor lane.
    {&kRowBeginPlayFakeRadarWalker,       "fakeRadarWalker.ReceiveBeginPlay"},
    // The jumping alien cutout: its begin play arms the timer that throws when this machine's player is in sight, and its
    // box shows it for whoever this machine sees in it. The host's cutout crosses (coop/world/event_show_sync).
    {&kRowBeginPlayAlienJump,             "alienJump.ReceiveBeginPlay"},
    {&kRowBoxAlienJump,                   "alienJump.box"},
    // The Ariral ship's fade, forward, ends in sixteen mails, which the host's own end sends to every inbox; a guest's
    // ship appears by the host's word (coop/world/event_show_sync), and its fade's end adds none of its own.
    {&kRowFadeEndArirShip,                "arirShipAppear.fadeEnd"},
    {&kRowTickArgySpawner,                "argySpawner.ReceiveTick"},

    // The ambient creatures and fixtures, the host's: the deer and walking tree roll absolute map points and the npc lane
    // mirrors what the host rolled; the hexahive's field of dirt holes and the beehive's branches cross on the fixture lane.
    // The deer, tree and hexahive tickers roll in their tick; the beehive ticker's spawn is its looping timer's handler,
    // refused as the cockroach master's timer rows are.
    {&kRowReceiveTickTickerDeerSpawner,     "deerSpawner.ReceiveTick"},
    {&kRowReceiveTickTickerTreeSpawner,     "treeSpawner.ReceiveTick"},
    {&kRowReceiveTickTickerHexahiveSpawner, "hexahiveSpawner.ReceiveTick"},
    {&kRowSpawnTickerBeehiveSpawner,        "beehiveSpawner.spawn"},
    // The mannequin spawner: its tick is the only root of its graph (ubergraph entry 1788), and the walker's spawn, its
    // Delay resumes and the reap of the walkers it counts are all scheduled from that entry, in exclusive branches, so the
    // tick's row refuses every one. The host's walker, the statue's stand swap and its end cross as keyed props.
    {&kRowReceiveTickTickerMannequinSpawner, "mannequinSpawner.ReceiveTick"},
    // The orb event's spawner: its tick counts player 0's laps around it, and past maxlaps mints an npc_orborb_C on the
    // navmesh 200 m from that camera. On a client player 0 is the client, so its own tick would mint a private orb the
    // host never saw. The host's orb crosses by the birth catch and its encounter is the host's
    // (coop/creatures/orb_authority).
    {&kRowReceiveTickBlackballSpawner,       "blackballSpawner.ReceiveTick"},
    // The gore slithers' spawner: spawn() puts a dirt hole and props beside the slither it births, so
    // the birth rule alone would leave a client its own of those; the whole body is refused.
    {&kRowSpawnGoreSlithersSpawner,          "goreSlithersSpawner.spawn"},
    // The plant spawners: each product is a growingPlant_C, which the host's plant_sync sends as PlantState, so a
    // client's own would stand apart from the host's under another key. The winter bush ticker's timer entry plants
    // one bush on a random trace (ticker_bushSpawning UG @206, spawnBush). A spore's hit plants a shroom_7 at the hit
    // point on grass, dirt or gravel (mushroomSpore UG @29); a client's own hit would plant beside the host's. The
    // church's trySpawnHerb rolls the stolas herb while it rains, from its begin play and its tick (outsideChurch UG @2116).
    {&kRowSpawnBushTickerBushSpawning,    "bushSpawning.spawnBush"},
    {&kRowSphereHitMushroomSpore,         "mushroomSpore.SphereHit"},
    {&kRowTrySpawnHerbOutsideChurch,      "outsideChurch.trySpawnHerb"},
    // The church's lightning roll, which puts an analyzer around player 0 that then strikes: the host rolls it, around
    // one player it picks (coop/world/storm_target), so a client's own roll would be a second storm.
    {&kRowFireLightningOutsideChurch,     "outsideChurch.fireLightningAtPlayer"},
    // The church strikes a player who leaves its box while it is angry: a client's church, angry with the host's state
    // (coop/world/church_state_sync), would take the player's input and break itself. The host's church strikes.
    {&kRowLightningStrikeOutsideChurch,   "outsideChurch.lightningStrike"},
    // The Erie's family, the host's. The births of its own classes are refused by the one birth rule (coop/world/shared_births);
    // these bodies do more. On a client's copy each would end the copy, bear or take a prop, or show a hint of its own: an Erie
    // hold's mint a frame after its begin play; the Erie zone's tick; a dug Erie's rise; an Erie plush's turn, which earns an
    // achievement. The living Erie itself is a creature: its copy's graph is parked (coop/creatures/npc_mirror_families).
    {&kRowErieHoldGraph,                  "erieHold.mint", false, kEntryErieHoldMint},
    {&kRowErieZoneTick,                   "erieZone.ReceiveTick"},
    {&kRowErieRiseDone,                   "erieRise.OnCompleted"},
    {&kRowErieRiseNotify,                 "erieRise.OnNotifyBegin"},
    {&kRowEriePlushTurn,                  "eriePlush.fuck"},
    // The Igetis's copy: a player's nearness would start its walk to the device, which the host's start does
    // (coop/world/hole_sync), and the walk's last notify would throw a capsule beside the host's, a prop.
    {&kRowNearIgetis,                     "igetis.near", /*mirrorsOnly=*/true},
    {&kRowThrowIgetis,                    "igetis.throw", /*mirrorsOnly=*/true},
    {&kRowBoxHole,                        "hole.box"},
    // The lockers' dice: a head in one, a corpse in one. The host's are sent (coop/world/locker_contents_sync).
    {&kRowTickerLockerhead,               "gamemode.ticker_lockerhead"},
    // The level's own rolls over what every peer shares.
    {&kRowAirRune,                        "airRuneBox.overlap"},
    {&kRowWaterRune,                      "waterRuneTrigger.overlap"},
    {&kRowArgCheck,                       "argcSpawn.check"},
    {&kRowArgWhBegin,                     "argWhSpawn.ReceiveBeginPlay"},
    {&kRowTreeGifts,                      "xmasTree.spawnGifts"},
    {&kRowTreeBoots,                      "xmasTree.fillBoots"},
    {&kRowSugarcane,                      "sugarcaneGrower.ReceiveTick"},
    {&kRowAltarMound,                     "furfurAltarSpawner.ReceiveTick"},
    {&kRowSpooker,                        "spooker.launch"},
};
// The tags of the level's own rolls, which their red (own_roll_red=rows) leaves out together.
constexpr const char* kOwnRollTags[] = {
    "airRuneBox.overlap",  "waterRuneTrigger.overlap", "argcSpawn.check",             "argWhSpawn.ReceiveBeginPlay",
    "xmasTree.spawnGifts", "xmasTree.fillBoots",       "sugarcaneGrower.ReceiveTick", "furfurAltarSpawner.ReceiveTick",
    "spooker.launch",
};
constexpr int kRowCount = static_cast<int>(std::size(kRows));
constexpr int kTagBase = 0x53410000;   // 'SA', then the row

// Refusals per row, for the log: the first and then each power of two, so a refused tick proves itself
// without a line a second. Game thread, as the gate's callbacks are.
std::uint64_t g_refused[kRowCount] = {};
SG::EntryReader g_entry;   // of the one ubergraph a row refuses an entry of

SG::Verdict OnRowPre(const SG::Call& call) {
    if (!IsActiveClientSession()) return SG::Verdict::Run;
    const int row = call.tag - kTagBase;
    if (row < 0 || row >= kRowCount) return SG::Verdict::Run;
    // The materialising test is for the mirror's begin play, which runs before the mirror is noted.
    if (kRows[row].mirrorsOnly && !coop::world_actor_sync::IsMirroredActor(call.object) &&
        coop::world_actor_sync::MaterializingActor() != call.object)
        return SG::Verdict::Run;
    if (kRows[row].entry >= 0 && g_entry.Of(call) != kRows[row].entry) return SG::Verdict::Run;
    // The Furfur's disappear is the sight lane's to judge while its own watch is made; this row is its fallback.
    if (kRows[row].row == &kRowDisappearWendussy && coop::furfur_sight::OwnsDisappear()) return SG::Verdict::Run;
    const std::uint64_t n = ++g_refused[row];
    if ((n & (n - 1)) == 0)
        UE_LOGI("spawn_authority[%s]: client-refuse %p (call #%llu)", kRows[row].tag, call.object,
                static_cast<unsigned long long>(n));
    return SG::Verdict::Cancel;
}

std::atomic<bool> g_watched{false};

// The drills' red arms leave rows out of the table, so a drill that reads the refusal counters must fail. The creature drill's
// arm leaves all four ambient rows out, the field drill's the hexahive's and the beehive's, the mannequin drill's (`no_row`) the
// mannequin spawner's, the mushroom drill's (`no_spawner_row`, `no_spore_row`) the mushroom spawner's spawn and the spore's hit,
// the Cookier drill's (`rows`) the Cookier's two runs, the visitors drill's (`screen_visit_sphere_off`) the TARDIS's
// sphere, the strike drill's (`own_roll`) the church's lightning roll, the Erie drill's (`erie_rows_off`) the Erie
// family's, the births drill's (`tv`) the TV spawner's, the ghost car drill's (`box`) its box, the hole drill's
// (`throw`) the Igetis's throw, the locker drill's (`red`) the lockers' dice, and the level's own rolls' (`rows`)
// theirs. Read once, at the install.
bool LeftOutByRedArm(const char* tag) {
    static const bool ownRollArm = coop::config::ResolveEnum(::coop::config_registry::rows::own_roll_red) == "rows";
    if (ownRollArm)
        for (const char* own : kOwnRollTags)
            if (std::strcmp(tag, own) == 0) return true;
    const bool fixtureRow = std::strcmp(tag, "hexahiveSpawner.ReceiveTick") == 0 || std::strcmp(tag, "beehiveSpawner.spawn") == 0;
    const bool creatureRow = std::strcmp(tag, "deerSpawner.ReceiveTick") == 0 || std::strcmp(tag, "treeSpawner.ReceiveTick") == 0;
    const bool mannequinRow = std::strcmp(tag, "mannequinSpawner.ReceiveTick") == 0;
    const bool mushroomSpawnerRow = std::strcmp(tag, "mushroomSpawner.Spawn") == 0;
    const bool mushroomSporeRow = std::strcmp(tag, "mushroomSpore.SphereHit") == 0;
    const bool cookierRow = std::strncmp(tag, "cookier.", 8) == 0;
    static const bool cookierArm = coop::config::ResolveEnum(::coop::config_registry::rows::cookier_red) == "rows";
    const bool tardisRow = std::strcmp(tag, "tardis.sphere") == 0;
    static const bool creatureArm = coop::config::ResolveEnum(::coop::config_registry::rows::ambient_creature_red) == "no_rows";
    static const bool fieldArm = coop::config::ResolveEnum(::coop::config_registry::rows::ambient_field_red) == "no_rows";
    static const bool mannequinArm = coop::config::ResolveEnum(::coop::config_registry::rows::mannequin_drill) == "no_row";
    static const std::string mushroomArm = coop::config::ResolveEnum(::coop::config_registry::rows::mushroom_red);
    if (cookierArm && cookierRow) return true;
    static const bool possessorArm = coop::config::ResolveFlag(::coop::config_registry::rows::possessor_rows_off);
    if (possessorArm && std::strncmp(tag, "kerfusPossessor.", 16) == 0) return true;
    static const bool tardisArm = coop::config::ResolveFlag(::coop::config_registry::rows::screen_visit_sphere_off);
    static const bool tvArm = coop::config::ResolveEnum(::coop::config_registry::rows::births_red) == "tv";
    if (tvArm && std::strcmp(tag, "tvSpawner.ReceiveBeginPlay") == 0) return true;
    static const bool strikeArm = coop::config::ResolveEnum(::coop::config_registry::rows::strike_red) == "own_roll";
    if (strikeArm && std::strcmp(tag, "outsideChurch.fireLightningAtPlayer") == 0) return true;
    static const bool ghostcarArm = coop::config::ResolveEnum(::coop::config_registry::rows::ghost_car_red) == "box";
    if (ghostcarArm && std::strcmp(tag, "ghostcarSpawner.box") == 0) return true;
    static const bool erieArm = coop::config::ResolveFlag(::coop::config_registry::rows::erie_rows_off);
    if (erieArm && std::strncmp(tag, "erie", 4) == 0) return true;
    if (std::strcmp(tag, "igetis.throw") == 0 && coop::dev::hole_red::Is("throw")) return true;
    if (std::strcmp(tag, "hole.box") == 0 && coop::dev::hole_red::Is("box")) return true;
    static const bool argyArm = coop::config::ResolveEnum(::coop::config_registry::rows::argy_drill) == "no_row";
    if (argyArm && std::strcmp(tag, "argySpawner.ReceiveTick") == 0) return true;
    static const bool lockerArm = coop::config::ResolveEnum(::coop::config_registry::rows::locker_drill) == "red";
    if (lockerArm && std::strcmp(tag, "gamemode.ticker_lockerhead") == 0) return true;
    return (creatureArm && (creatureRow || fixtureRow)) || (fieldArm && fixtureRow) || (mannequinArm && mannequinRow) ||
           (mushroomArm == "no_spawner_row" && mushroomSpawnerRow) || (mushroomArm == "no_spore_row" && mushroomSporeRow) ||
           (tardisArm && tardisRow);
}

}  // namespace

uint64_t RefusalCount(const char* tag) {
    for (int i = 0; i < kRowCount; ++i)
        if (std::strcmp(kRows[i].tag, tag) == 0) return g_refused[i];
    return 0;
}

// Refuse only while an active client session exists: the running flag flips true in the session
// start and false in the stop, which every disconnect path reaches; a bare role gate would bleed the
// refusal into single player after the session.
bool IsActiveClientSession() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Client;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched.exchange(true, std::memory_order_acq_rel)) return;
    int watched = 0;
    for (int i = 0; i < kRowCount; ++i) {
        if (LeftOutByRedArm(kRows[i].tag)) {
            UE_LOGI("spawn_authority: red arm -- the row %s is left out", kRows[i].tag);
            continue;
        }
        if (SG::WatchName(*kRows[i].row, kTagBase + i, &OnRowPre, nullptr)) {
            ++watched;
        } else {
            UE_LOGE("spawn_authority: the watch on %ls::%ls did not register -- a client runs it",
                    kRows[i].row->Class(), kRows[i].row->Name());
        }
    }
    UE_LOGI("spawn_authority: %d/%d spawner watches registered by class and name, each live once the game "
            "thread resolves its names; refused only on an active client session", watched, kRowCount);
}

}  // namespace coop::spawn_authority
