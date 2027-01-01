// harness/autotest/autotest_dispatch.cpp -- see harness/autotest_dispatch.h. Each routine is
// named at its declaration in harness/autotest/drill_threads.h.

#include "harness/autotest_dispatch.h"

#include "harness/autotest.h"
#include "harness/autotest/broomstroke.h"   // the drill that declares itself

#include "harness/autotest/slip_drill.h"
#include "harness/autotest/driveslot.h"
#include "coop/session/join_seed.h"  // the inline seed selftest
#include "coop/config/config.h"
#include "coop/dev/arir_rep_drill.h"
#include "coop/dev/atv_gate_drill.h"
#include "coop/dev/guest_act_sound_drill.h"
#include "coop/dev/virus_drill.h"
#include "coop/dev/ghost_car_drill.h"
#include "coop/dev/wire_drill.h"
#include "coop/dev/madness_drill.h"
#include "coop/dev/kerfus_wheel_drill.h"
#include "coop/dev/atv_cut_drill.h"
#include "coop/dev/atv_engine_drill.h"
#include "coop/dev/atv_riders_drill.h"
#include "coop/dev/atv_seat_drill.h"
#include "coop/dev/cremator_drill.h"
#include "coop/dev/bulk_record_drill.h"
#include "coop/dev/drive_box_drill.h"
#include "coop/dev/drive_deny_drill.h"
#include "coop/dev/roach_drill.h"
#include "coop/dev/build_place_drill.h"
#include "coop/dev/light_string_drill.h"
#include "coop/dev/story_drill.h"
#include "coop/dev/easter_drill.h"
#include "coop/dev/npc_rest_drill.h"
#include "coop/dev/npc_pace_drill.h"
#include "coop/dev/quit_drill.h"
#include "coop/dev/roll_drill.h"
#include "coop/dev/rod_strike_drill.h"
#include "coop/dev/lightning_drill.h"
#include "coop/dev/rows_drill.h"
#include "coop/dev/wolfgang_drill.h"
#include "coop/dev/access_drill.h"
#include "coop/dev/story_trigger_drill.h"
#include "coop/dev/a1_drill.h"
#include "coop/dev/births_drill.h"
#include "coop/dev/show_census.h"
#include "coop/dev/show_drill.h"
#include "coop/dev/backup_skin_drill.h"
#include "coop/dev/own_skin_drill.h"
#include "coop/dev/skin_import_drill.h"
#include "coop/dev/skins_convert_drill.h"
#include "coop/dev/data_place_drill.h"
#include "coop/dev/skins_screen_drill.h"
#include "coop/dev/catalog_drill.h"
#include "coop/dev/hexpillar_drill.h"
#include "coop/dev/own_roll_drill.h"
#include "coop/dev/server_skin_drill.h"
#include "coop/dev/wisp_drill.h"
#include "coop/dev/dish_server_drill.h"
#include "coop/dev/lobby_facts_drill.h"
#include "coop/dev/native_dialog_drill.h"
#include "coop/dev/report_window_drill.h"
#include "coop/dev/settings_check_drill.h"
#include "coop/dev/generator_drill.h"
#include "coop/dev/item_contents_drill.h"
#include "coop/dev/director/director.h"
#include "coop/dev/mannequin_walker_drill.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <string>

namespace harness::autotest {
namespace {

namespace cfg = coop::config;

const char* RoleStr(coop::net::Role role) {
    return role == coop::net::Role::Host ? "host" : "client";
}

// Spawn `thread` detached when env `envKey` is "1".
void SpawnIf(const char* envKey, const char* label,
             LPTHREAD_START_ROUTINE thread, coop::net::Role role) {
    if (cfg::ReadEnv(envKey) != "1") return;
    UE_LOGI("harness: %s=1 (%s) -- spawning %s thread", envKey, RoleStr(role), label);
    if (HANDLE h = ::CreateThread(nullptr, 0, thread, nullptr, 0, nullptr)) {
        ::CloseHandle(h);
    }
}

// The same for a drill armed by a config row, which a rig sets and the peer's config census
// confirms.
void SpawnIfRow(const coop::config_registry::FlagRow& row, const char* label,
                LPTHREAD_START_ROUTINE thread, coop::net::Role role) {
    if (!cfg::ResolveFlag(row)) return;
    UE_LOGI("harness: %s=1 (%s) -- spawning %s thread", row.row->key, RoleStr(role), label);
    if (HANDLE h = ::CreateThread(nullptr, 0, thread, nullptr, 0, nullptr)) {
        ::CloseHandle(h);
    }
}

// The same for a drill whose row names its arms: any value but off spawns the thread, which reads the row again to
// pick its arm.
void SpawnIfEnum(const coop::config_registry::EnumRow& row, const char* label,
                 LPTHREAD_START_ROUTINE thread, coop::net::Role role) {
    const std::string arm = cfg::ResolveEnum(row);
    if (arm == "off") return;
    UE_LOGI("harness: %s=%s (%s) -- spawning %s thread", row.row->key, arm.c_str(), RoleStr(role), label);
    if (HANDLE h = ::CreateThread(nullptr, 0, thread, nullptr, 0, nullptr)) {
        ::CloseHandle(h);
    }
}

}  // namespace

bool IsClientRole() {
    // Latched, one resolve per process: the routines call this from their worker threads after
    // boot, and the role cannot change within a launch.
    static const bool isClient =
        cfg::ResolveEnum(coop::config_registry::rows::net_role) == "client";
    return isClient;
}

void SpawnEnvGatedTests(coop::net::Role role) {
    // The grab test: the host drives grab, move and release through the PhysicsHandle UFunctions;
    // the client only scans.
    SpawnIf("VOTVCOOP_RUN_GRAB_TEST", "grab test", &GrabTestThread, role);
    // The held-clump test: the host spawns and holds a trash clump; the client mirrors it by eid,
    // kinematic while held and physical on release.
    SpawnIf("VOTVCOOP_RUN_CLUMP_TEST", "held-clump mannequin e2e test", &ClumpTestThread, role);
    // The clump visibility probe, solo: spawns a bare clump and logs its StaticMesh asset.
    SpawnIf("VOTVCOOP_RUN_CLUMPVIS_PROBE", "clump visibility probe", &ClumpVisProbeThread, role);
    // The world-rules probe, both peers: reads the running rules and logs every rule.
    SpawnIf("VOTVCOOP_RUN_WORLDRULES_PROBE", "world-rules probe", &WorldRulesProbeThread, role);
    // The chipPile grab test: the host fires a real use press at a tracked pile and measures
    // whether the morphed clump lands in its hand and the client's mirror converts.
    SpawnIf("VOTVCOOP_RUN_CHIPPILE_TEST", "chipPile grab test", &ChipPileTestThread, role);
    // The puppet-grab probe: the host runs playerGrabbed on the slot-1 puppet and measures whether
    // the puppet holds the clump and its tick keeps it at the hand.
    SpawnIf("VOTVCOOP_RUN_PUPPET_GRAB_PROBE", "puppet-grab probe", &PuppetGrabProbeThread, role);
    // The synthetic GrabIntent test: the client sends a GrabIntent for a mirrored pile; the host
    // runs the grab on the puppet, broadcasts the convert and drives the held clump.
    SpawnIf("VOTVCOOP_RUN_GRAB_INTENT_TEST", "synthetic GrabIntent test", &GrabIntentTestThread, role);
    SpawnIf("VOTVCOOP_RUN_HOSTTHROW", "host-throw scenario (director walk, client watcher)", &HostThrowThread, role);
    SpawnIf("VOTVCOOP_RUN_PILELOOK", "pile-look census (every named pile's mesh rotation, both peers)", &PileLookThread, role);
    // The host-drift scenario: the host destroys and moves some of its own piles before connect,
    // so the client's join sweep sees real orphans.
    SpawnIf("VOTVCOOP_RUN_PILE_DRIFT", "host-drift pile scenario", &PileDriftScenarioThread, role);

    SpawnIf("VOTVCOOP_RUN_TRASH_PARK", "trash morph gate red/green probe", &TrashParkProbeThread, role);
    SpawnIf("VOTVCOOP_RUN_DRIVESLOT", "desk drive slot two-peer test", &DriveSlotTestThread, role);
    SpawnIf("VOTVCOOP_RUN_BROOM_STROKE", "broom stroke, both peers and both directions", &BroomStrokeProbeThread, role);
    // The flashlight test, both peers: each toggles its own flashlight, and the other's puppet
    // must reflect it through the item-activate path.
    SpawnIf("VOTVCOOP_RUN_FLASHLIGHT_TEST", "flashlight test", &FlashlightTestThread, role);
    // The config-corpus selftest, solo: the real ini lexer over a corpus directory plus the
    // fault-injection controls and the runtime layer's SetValue checks.
    SpawnIf("VOTVCOOP_RUN_CONFIG_SELFTEST", "config-corpus selftest", &ConfigSelftestThread, role);
    // The join-seed delta-math selftest is pure and engine-free, so it runs inline; the smoke
    // driver greps its PASS/FAIL lines.
    if (cfg::ReadEnv("VOTVCOOP_RUN_SEED_SELFTEST") == "1") coop::join_seed::RunSelfTest();
    // The join-window email drill: the host authors at the solo and in-window instants; pair with
    // VOTVCOOP_SEED_DISABLE=1 for the red run.
    SpawnIf("VOTVCOOP_RUN_SEED_DRILL", "seed drill", &SeedDrillThread, role);
    SpawnIf("VOTVCOOP_RUN_SCANPARITY", "scan-hub parity drill", &ScanParityThread, role);
    // The weather test, host only: forces rain on and off; the client applies it over the wire.
    SpawnIf("VOTVCOOP_RUN_WEATHER_TEST", "weather test", &WeatherTestThread, role);
    // The save-block test, client only: calls saveToSlot and judges that the gate refused it. Both save tests wait for the
    // join; the thread that starts them subscribes, before the queued dial runs.
    if (cfg::ReadEnv("VOTVCOOP_RUN_SAVEBLOCK_TEST") == "1" || cfg::ReadEnv("VOTVCOOP_RUN_SAVEBTN_TEST") == "1")
        WatchJoinForSaveTests();
    SpawnIf("VOTVCOOP_RUN_SAVEBLOCK_TEST", "save-block test", &SaveBlockTestThread, role);
    // The save-button test, client only: drives the escape press so the pause menu's disabled
    // Save button is observable.
    SpawnIf("VOTVCOOP_RUN_SAVEBTN_TEST", "save-button test", &SaveBtnDisableTestThread, role);
    // The prop-reap test, both peers: forces a synthetic dead local prop Element and verifies the
    // reaper evicts it.
    SpawnIf("VOTVCOOP_RUN_PROPREAP_TEST", "prop-reap test", &PropReapTestThread, role);
    // The re-seed probe, both peers: after settle, re-seeds and logs how many live keyed props the
    // boot seed missed.
    SpawnIf("VOTVCOOP_RUN_RESEED_TEST", "re-seed probe", &ReSeedTestThread, role);
    // The ragdoll test, both peers: the client drives its own ragdollMode; the host watches its
    // slot-1 puppet flip through the pose stream's ragdoll bit.
    SpawnIf("VOTVCOOP_RUN_RAGDOLL_TEST", "ragdoll e2e test", &RagdollTestThread, role);
    // The puppet-frame shot: the host frames the standing slot-1 puppet and holds it for the
    // nameplate screenshot.
    SpawnIf("VOTVCOOP_RUN_PUPPET_FRAME", "puppet-frame nameplate shot", &PuppetFrameThread, role);
    // The damage-flash test, both peers: the client lowers its own health, and the host's slot-1
    // nameplate must flash red from the streamed health.
    SpawnIf("VOTVCOOP_RUN_DAMAGE_TEST", "damage flash e2e test", &DamageTestThread, role);
    // The puppet-damage hazard probe: the host applies Add Player Damage to the slot-1 puppet and
    // diffs its own health, confirming player health is the shared per-machine save slot.
    SpawnIf("VOTVCOOP_RUN_DMGHAZARD_TEST", "damage-hazard #6 probe", &DmgHazardTestThread, role);
    // The hit delivery test: the host delivers a synthetic PlayerHit to slot 1, the client applies it,
    // and the streamed health drop flashes the host's puppet.
    SpawnIf("VOTVCOOP_RUN_PLAYERDMG_TEST", "PlayerHit delivery e2e", &PlayerDamageTestThread, role);
    // The native death chain, solo and sessionless: a lethal Add Player Damage, the whole native
    // death, its timeline and the dead-window memory differential.
    SpawnIf("VOTVCOOP_RUN_DEATH_TEST", "native death chain", &DeathTestThread, role);
    // The ragdoll spawn probe, single instance: spawns playerRagdoll_C by hand and dumps it against
    // a real ragdollMode body.
    SpawnIf("VOTVCOOP_RUN_RAGDOLL_SPAWN_PROBE", "xray-ragdoll spawn probe", &RagdollSpawnProbeThread, role);

    // The menu-travel probe, solo: finds which command travels gameplay to menu.
    SpawnIf("VOTVCOOP_RUN_MENUTRAVEL_PROBE", "menu-travel probe", &MenuTravelProbeThread, role);

    // The re-load churn probe, solo: gameplay to menu to re-load N times, censusing every live
    // world's PersistentLevel and WorldSettings chain; the negative control for a rejoin crash
    // with no coop layer present.
    SpawnIf("VOTVCOOP_RUN_RELOAD_CHURN", "re-load churn probe", &ReloadChurnProbeThread, role);

    // The zero-AV drill, solo: a fake decommitted-page object; the bare liveness check faults
    // exactly once and CachedObjRef::Alive answers with no AV.
    SpawnIf("VOTVCOOP_RUN_ISLIVE_DRILL", "islive zero-AV drill", &IsLiveDrillThread, role);

    // The fog probe, solo: forces fog on, samples the density and actors, then runs the clear
    // sequence.
    SpawnIf("VOTVCOOP_RUN_FOG_PROBE", "fog probe", &FogProbeThread, role);

    // The HUD red-tint discriminator, solo: collapses the damage indicator's arms one at a time,
    // with a screenshot marker per arm.
    SpawnIf("VOTVCOOP_RUN_HUD_TINT_PROBE", "HUD red-tint discriminator", &HudTintProbeThread, role);

    // The event force-now smoke: the host resolves the obelisk box badge, forces it, and asserts
    // shots go from 1 to 0 through the native overlap dispatch.
    SpawnIf("VOTVCOOP_RUN_EVENTFORCE_TEST", "event force-NOW smoke", &EventForceTestThread, role);

    // The base radar alarm test: the host forces the trigger on, then off; the lane must broadcast
    // both edges and the client must log its replay applies.
    SpawnIf("VOTVCOOP_RUN_ALARMFORCE_TEST", "alarm lane e2e driver", &AlarmForceTestThread, role);

    // The wisp mirror-lane test: the host forces the swarm, then midday, so the self-despawns
    // invisible to ProcessEvent exercise the broadcast from the creature's end of play.
    SpawnIf("VOTVCOOP_RUN_WISPLANE_TEST", "wisp mirror-lane e2e", &WispLaneTestThread, role);

    // The killerwisp acquisition probe: read-only FSM sampling with the host teleported away, to
    // localise where the chain breaks.
    SpawnIf("VOTVCOOP_RUN_KWISP_PROBE", "killerwisp acquisition probe", &KwispProbeThread, role);

    // The pause-guard test: the client pauses its world through the game's own verb, and the
    // no-pause invariant must clear it within about a tick.
    SpawnIf("VOTVCOOP_RUN_PAUSE_TEST", "pause-guard e2e", &PauseGuardTestThread, role);

    // The movement oscillator: circles the local player so the other peer's interpolation has a
    // moving source; enable on one peer and read the other's pose diagnostic.
    SpawnIf("VOTVCOOP_RUN_MOVE_OSC", "move oscillator (interp verify)", &MoveOscThread, role);

    SpawnIf("VOTVCOOP_RUN_BEAM_LOOK", "flashlight beam look (shadow flags, captures)", &BeamLookThread, role);
    // The flashlight battery: each peer's runs out in turn and the other reads its puppet's light.
    SpawnIf("VOTVCOOP_RUN_FLASH_BATTERY", "flashlight battery drill", &FlashBatteryThread, role);
    SpawnIf("VOTVCOOP_RUN_DESK_VIEW", "desk signal view drill", &DeskViewThread, role);
    SpawnIfEnum(coop::config_registry::rows::cap_label_drill, "refiner cap label drill", &CapLabelThread, role);
    SpawnIf("VOTVCOOP_RUN_DISH_SOUND", "dish slew sound drill", &DishSoundThread, role);
    // The save notice: the game's own save with and without an event, read on both peers.
    SpawnIf("VOTVCOOP_RUN_SAVE_NOTICE", "save notice drill", &SaveNoticeThread, role);
    SpawnIf("VOTVCOOP_RUN_VENT_CRAWLER", "vent crawler drill", &VentCrawlerThread, role);
    SpawnIf("VOTVCOOP_RUN_CAN_STATE", "canned food state drill", &CanStateThread, role);
    SpawnIf("VOTVCOOP_RUN_FOOD_STATE", "world food state drill", &FoodStateThread, role);
    SpawnIfEnum(coop::config_registry::rows::world_sound_drill, "world sound drill", &WorldSoundThread, role);
    // Containers: photos in a record, a nested container, a garbage container, a container that breaks.
    SpawnIf("VOTVCOOP_RUN_CONTAINER_GAPS", "container gaps drill", &ContainerGapsThread, role);
    SpawnIf("VOTVCOOP_RUN_MUSHROOM", "mushroom drill", &MushroomThread, role);

    SpawnIf("VOTVCOOP_RUN_PLANT_STATE", "plant drill", &PlantStateThread, role);
    // The cargo lift, the base's elevator, as each peer sees it.
    SpawnIfRow(coop::config_registry::rows::cargo_lift_drill, "cargo lift drill", &CargoLiftThread, role);
    // The signal desk's back plates and a station's door, as each peer sees them.
    SpawnIfEnum(coop::config_registry::rows::cover_drill, "cover drill", &CoverThread, role);
    SpawnIf("VOTVCOOP_RUN_FARM_HARVEST", "farm harvest drill", &FarmHarvestThread, role);
    SpawnIf("VOTVCOOP_RUN_SV_REQUEST", "sv.request drill", &SvRequestThread, role);
    SpawnIf("VOTVCOOP_RUN_MODULE_BUY", "module row drill", &ModuleBuyThread, role);
    // Two peers' discs in one slot.
    SpawnIfEnum(coop::config_registry::rows::disc_race_drill, "disc race drill", &DiscRaceThread, role);
    // A device's claim when its user ragdolls.
    SpawnIf("VOTVCOOP_RUN_SEAT_RAGDOLL", "seat ragdoll drill", &SeatRagdollThread, role);
    // How steadily the delivery drone flies and hovers on each peer.
    SpawnIf("VOTVCOOP_RUN_DRONE_HOVER", "drone hover drill", &DroneHoverThread, role);
    // The base computer's short circuit on both peers.
    SpawnIfEnum(coop::config_registry::rows::desk_short_drill, "desk short drill", &DeskShortThread, role);
    SpawnIf("VOTVCOOP_RUN_CHIPPER_FEED", "chipper feed drill", &ChipperFeedThread, role);
    SpawnIf("VOTVCOOP_RUN_HACKSAW", "hacksaw drill", &HacksawThread, role);
    // A client's coin gun sale, on both peers.
    SpawnIf("VOTVCOOP_RUN_COINSALE", "coin sale drill", &CoinsaleThread, role);
    // A glowstick stuck to a surface, on every peer.
    SpawnIfEnum(coop::config_registry::rows::glowstick_drill, "glowstick drill", &GlowstickThread, role);
    // The bot-director halt probe, solo: measures the path query over the baked NavMesh and a
    // reflected AddMovementInput moving the possessed body.
    SpawnIf("VOTVCOOP_RUN_NAV_PROBE", "nav HALT probe (director Phase-0)", &NavHaltProbeThread, role);

    // The director's walked-grab scenario, solo-runnable: the brain walks the possessed player to
    // an open chipPile over the NavMesh and grabs it, clearing a full hand first.
    SpawnIf("VOTVCOOP_RUN_DIRECTOR_WALKGRAB", "bot-director walked grab", &coop::director::WalkGrabDirectorThread, role);

    // The container-take probe, solo: walks to a placed non-empty container, drives the human take
    // chain, and measures whether the take executed.
    SpawnIf("VOTVCOOP_RUN_CTAKE_PROBE", "container-take input probe (director Phase-2)", &coop::director::ContainerTakeProbeThread, role);

    // The container race: two peers walk to the same container and take the same item at a
    // barrier; each counts locally afterwards, and the driver sums across peers.
    SpawnIf("VOTVCOOP_RUN_CTAKE_RACE", "container concurrent-take race (director Phase-2)", &coop::director::ContainerRaceThread, role);

    // The grab race: two peers aim at the same keyed prop and grab it at a barrier; each logs who holds it after.
    SpawnIf("VOTVCOOP_RUN_GRAB_RACE", "prop grab race (one holder)", &coop::director::GrabRaceThread, role);

    // The after-join end-reason drill: the host kicks slot 1 once it is seated and in the world;
    // the client's log must carry the DISCONNECTED notice with the moderation code.
    SpawnIf("VOTVCOOP_RUN_KICK_PROBE", "kick probe (the after-join end-reason notice)", &KickProbeThread, role);

    // The connection-cap drill: the seated client opens six more silent connections from its
    // own address; the host must park at most four, refuse the rest with the flood code, and
    // park one more after the refusal lifts.
    SpawnIf("VOTVCOOP_RUN_FLOOD_PROBE", "flood probe (the per-address connection cap)", &FloodProbeThread, role);

    // The script-body gate drill: Blueprint verbs refused per call on one of two signal servers,
    // on every dispatch route, with state observables and a negative arm.
    SpawnIfEnum(coop::config_registry::rows::script_gate_drill, "script-body gate drill",
               &ScriptGateDrillThread, role);
    // The chosen folder's drill in a hosted boot: its arm of a start without the folder.
    SpawnIfEnum(coop::config_registry::rows::data_place_drill, "data place drill", &coop::dev::data_place_drill::Thread,
                role);
    // The Skins screen's drill in a hosted world: its pause arm (the menu arms are SpawnMenuDrills').
    SpawnIfEnum(coop::config_registry::rows::skins_screen_drill, "skins screen drill", &coop::dev::skins_screen_drill::Thread,
                role);
    // The spawn-menu cross-peer drill: the client drives the menu's own spawn, both peers diff
    // their own world for the catalog row.
    SpawnIf("VOTVCOOP_RUN_MENUSPAWN_DRILL", "spawn-menu cross-peer drill", &MenuSpawnDrillThread, role);

    // The run-ending drill: a real menu travel from a non-UI author must be refused, the world
    // kept and the player revived and un-paused, while the pause menu's own quit stays allowed.
    SpawnIf("VOTVCOOP_RUN_RUNEND_DRILL", "run-ending seam drill", &RunEndDrillThread, role);

    // The slip drill: a zero-damage ragdoll with `dead` already set must be shown to re-enter the
    // death chain, and our seam shown to refuse the menu travel it asks for.
    SpawnIf("VOTVCOOP_RUN_SLIP_DRILL", "slip / death re-entry drill", &SlipDrillThread, role);
    SpawnIf("VOTVCOOP_RUN_SPILL", "spill drill", &SpillThread, role);
    SpawnIf("VOTVCOOP_RUN_GROUND_HOSE", "garden hose drill", &GroundHoseThread, role);
    // A friend's body near a radioactive crystal, and what it does to the host's saved maximum health.
    SpawnIf("VOTVCOOP_RUN_RADIATION", "radiation drill", &RadiationThread, role);

    // The ambient creatures: deer and walking trees; dirt holes and beehive branches; what a spawner's own roll bears.
    SpawnIf("VOTVCOOP_RUN_AMBIENT_CREATURE", "ambient creature drill", &AmbientCreatureThread, role);
    SpawnIf("VOTVCOOP_RUN_AMBIENT_FIELD", "ambient field drill", &AmbientFieldThread, role);
    SpawnIf("VOTVCOOP_RUN_SPAWNER_ROLL", "spawner roll drill", &SpawnerRollThread, role);
    // The cremator drill: the host pulls its lever and the client's copy must show the run, then show it again after a
    // rejoin (1); a client sent into the running machine must die by it (g3).
    SpawnIfEnum(coop::config_registry::rows::cremator_drill, "cremator drill", &coop::dev::cremator_drill::Thread, role);
    // A drive box pocketed and taken out of the inventory keeps its drives, on both peers.
    SpawnIfEnum(coop::config_registry::rows::drive_box_drill, "drive box drill", &coop::dev::drive_box_drill::Thread, role);
    // A record or a container's contents past the blob ceiling crosses as a bulk stream, on every peer (bigjoin: two clients).
    SpawnIfEnum(coop::config_registry::rows::bulk_record_drill, "bulk record drill", &coop::dev::bulk_record_drill::Thread, role);
    // A rack take denied after its drive's row came: the host destroys the drive on every peer.
    SpawnIfRow(coop::config_registry::rows::drive_deny_drill, "drive deny drill", &coop::dev::drive_deny_drill::Thread, role);
    // The roach lane's client-side effects: the roaches a client's cap lets it take, and its burger look.
    SpawnIfEnum(coop::config_registry::rows::roach_drill, "roach drill", &coop::dev::roach_drill::Thread, role);
    // A creature standing still, and its one step, on the pose stream.
    SpawnIfRow(coop::config_registry::rows::npc_rest_drill, "resting creature drill", &coop::dev::npc_rest_drill::Thread, role);
    // How often a near and a far creature's copy is moved on a client.
    SpawnIfRow(coop::config_registry::rows::npc_pace_drill, "creature pace drill", &coop::dev::npc_pace_drill::Thread, role);
    // The blood skeleton, a stepper and the Rozital ship, run on the host and shown on a client.
    SpawnIfEnum(coop::config_registry::rows::story_trigger_drill, "story trigger drill", &coop::dev::story_trigger_drill::Thread, role);
    // The a1 drill: the main effects of the script gate's loop naming, the fog's noise, the skin lines' switches and the
    // refused trip to a sub-level.
    SpawnIfEnum(coop::config_registry::rows::a1_drill, "a1 drill", &coop::dev::a1_drill::Thread, role);
    // The lobby-facts drill's host: the env host lists its lobby and turns its names off when the client asks (its client is a
    // menu peer, SpawnMenuDrills).
    SpawnIfEnum(coop::config_registry::rows::lobby_facts_drill, "lobby facts drill", &coop::dev::lobby_facts_drill::Thread, role);
    // The quit drill: the endings that close the game are refused, and the game's own checks and the player's Exit are not.
    SpawnIfEnum(coop::config_registry::rows::quit_drill, "quit drill", &coop::dev::quit_drill::Thread, role);
    // The class-resolve drill: the host spawns prop classes the client has not loaded, and the client must load and
    // mirror each.
    SpawnIfRow(coop::config_registry::rows::class_resolve_drill, "class-resolve drill", &ClassResolveDrillThread, role);
    // The item-spawn drill: the host spawns the items its refunds make, for each class its world has not loaded.
    SpawnIfRow(coop::config_registry::rows::item_spawn_drill, "item-spawn drill", &ItemSpawnDrillThread, role);
    // The woodchipper drill: the client pours a gas can and presses the button (1), or feeds a paper to the running
    // chipper (feed); the host judges each.
    SpawnIfEnum(coop::config_registry::rows::woodchipper_drill, "woodchipper drill", &WoodchipperThread, role);
    // The portable generator: the client's pour from a hand and from a carried can, and its switch, judged by the host.
    SpawnIfEnum(coop::config_registry::rows::generator_drill, "generator drill", &coop::dev::generator_drill::Thread, role);
    // The item-contents drill: a client forges what its held gas can holds; the host's count decides what is paid.
    SpawnIfEnum(coop::config_registry::rows::item_contents_drill, "item contents drill", &coop::dev::item_contents_drill::Thread, role);
    // The prop-properties tool: the host presses it on a prop it laid, the client takes a toolgun into its hand.
    SpawnIf("VOTVCOOP_RUN_PROP_PROPS", "prop-properties drill", &PropPropsThread, role);
    // The nightmare lane: both peers, or a staging value (sleeper, dreamer) for one.
    SpawnIfEnum(coop::config_registry::rows::nightmare_drill, "nightmare drill", &NightmareThread, role);
    SpawnIfEnum(coop::config_registry::rows::level_visit_drill, "level visit drill", &LevelVisitThread, role);
    // The ambient UFOs: the host's rolled paths reach a client's copies; a joiner is sent them at its ready edge.
    SpawnIfEnum(coop::config_registry::rows::ufo_drill, "UFO drill", &UfoDrillThread, role);
    // A guest's lightning rod: the host leads and judges.
    SpawnIfEnum(coop::config_registry::rows::rod_strike_drill, "rod strike drill", &coop::dev::rod_strike_drill::Thread, role);
    // /lightning and the host's notice: the host leads and judges.
    SpawnIfEnum(coop::config_registry::rows::lightning_drill, "lightning drill", &coop::dev::lightning_drill::Thread, role);
    // The Arirals' reputation: the host leads and judges.
    SpawnIfEnum(coop::config_registry::rows::arir_rep_drill, "arir rep drill", &coop::dev::arir_rep_drill::Thread, role);
    // The black orb: the host judges each encounter, a client's copy runs its part.
    SpawnIfEnum(coop::config_registry::rows::orb_drill, "orb drill", &OrbDrillThread, role);
    if (!cfg::ResolveString(coop::config_registry::rows::wisp_drill).empty()) {
        UE_LOGI("harness: wisp_drill set (%s) -- spawning wisp drill thread", RoleStr(role));
        if (HANDLE h = ::CreateThread(nullptr, 0, &coop::dev::wisp_drill::Thread, nullptr, 0, nullptr)) ::CloseHandle(h);
    }
    // What the servers' respawn button does to the farm, read on both peers.
    if (!cfg::ResolveString(coop::config_registry::rows::dish_server_drill).empty()) {
        UE_LOGI("harness: dish_server_drill set (%s) -- spawning dish server drill thread", RoleStr(role));
        if (HANDLE h = ::CreateThread(nullptr, 0, &coop::dev::dish_server_drill::Thread, nullptr, 0, nullptr)) ::CloseHandle(h);
    }
    // Who bears a creature in a two-player game: both peers, or the host alone.
    const std::string births = cfg::ResolveString(coop::config_registry::rows::births_drill);
    if (!births.empty() && births != "off") {
        UE_LOGI("harness: births_drill set (%s) -- spawning births drill thread", RoleStr(role));
        if (HANDLE h = ::CreateThread(nullptr, 0, &coop::dev::births_drill::Thread, nullptr, 0, nullptr)) ::CloseHandle(h);
    }
    // What a guest's copies of the Krampus, the Duende, the goreSlither and the antibreather do.
    const std::string rows = cfg::ResolveString(coop::config_registry::rows::rows_drill);
    if (!rows.empty() && rows != "off") {
        UE_LOGI("harness: rows_drill set (%s) -- spawning rows drill thread", RoleStr(role));
        if (HANDLE h = ::CreateThread(nullptr, 0, &coop::dev::rows_drill::Thread, nullptr, 0, nullptr)) ::CloseHandle(h);
    }
    // A guest's walls and nails, and its lay and take-up of rugs and posters: the host leads and judges.
    SpawnIfEnum(coop::config_registry::rows::build_place_drill, "build place drill", &coop::dev::build_place_drill::Thread, role);
    // The hung strings of lights: hung and taken down by either player, asks the host refuses, and what a joiner finds.
    SpawnIfEnum(coop::config_registry::rows::light_string_drill, "light string drill", &coop::dev::light_string_drill::Thread,
                role);
    // What story events, the Ariral ship, the Antibreather's cave and the Halloween pumpkins play and show on a guest,
    // and what a joiner finds of them.
    SpawnIfEnum(coop::config_registry::rows::story_drill, "story drill", &coop::dev::story_drill::Thread, role);
    // The Easter event: the rocket, the talk, the eggs, the goodbye and the angry bunny, and what a joiner finds.
    SpawnIfEnum(coop::config_registry::rows::easter_drill, "easter drill", &coop::dev::easter_drill::Thread, role);
    SpawnIfEnum(coop::config_registry::rows::roll_drill, "roll drill", &coop::dev::roll_drill::Thread, role);
    // A password changed while the game runs: who the host admits, who stays, what the list says.
    SpawnIfRow(coop::config_registry::rows::access_drill, "access drill", &coop::dev::access_drill::Thread, role);
    // What creatures show: the host raises them beside the guest and counts.
    SpawnIfEnum(coop::config_registry::rows::show_census, "show census", &coop::dev::show_census::Thread, role);
    // What creatures show: the copy's plays against the host's sends, and the states of a join.
    SpawnIfEnum(coop::config_registry::rows::show_drill, "show drill", &coop::dev::show_drill::Thread, role);
    // The backup skin: who sees the pak, who sees the shipped skin chosen behind it.
    SpawnIfEnum(coop::config_registry::rows::backup_skin_drill, "backup skin drill",
                &coop::dev::backup_skin_drill::Thread, role);
    // A player's own skin file: worn, seen by nobody else, and its list.
    SpawnIfEnum(coop::config_registry::rows::own_skin_drill, "own skin drill", &coop::dev::own_skin_drill::Thread, role);
    // The skin file the host wears, given to its guests.
    SpawnIfEnum(coop::config_registry::rows::server_skin_drill, "server skin drill",
                &coop::dev::server_skin_drill::Thread, role);
    // A guest's lift, lever and bolt sound at the device, not in the host's ear.
    SpawnIfEnum(coop::config_registry::rows::guest_act_sound_drill, "guest act sound drill",
                &coop::dev::guest_act_sound_drill::Thread, role);
    // The basalt pillars: dug, grown, struck and joined.
    SpawnIfEnum(coop::config_registry::rows::hexpillar_drill, "hexpillar drill", &coop::dev::hexpillar_drill::Thread, role);
    // The level's own rolls and the green fire, on both games.
    SpawnIfEnum(coop::config_registry::rows::own_roll_drill, "own roll drill", &coop::dev::own_roll_drill::Thread, role);
    // The ghost car: one for every player, and its hit reaches the player it hit.
    SpawnIfEnum(coop::config_registry::rows::ghost_car_drill, "ghost car drill", &coop::dev::ghost_car_drill::Thread, role);
    // A virus signal's screens: on the host's desk and the guest's.
    SpawnIfEnum(coop::config_registry::rows::virus_drill, "virus screens drill", &coop::dev::virus_drill::Thread, role);
    // Wolfgang: its body, its hunt, a cave of the guest's own, its young and its end.
    SpawnIfEnum(coop::config_registry::rows::wolfgang_drill, "wolfgang drill", &coop::dev::wolfgang_drill::Thread, role);
    // The wires: drawn, cut and joined.
    SpawnIfEnum(coop::config_registry::rows::wire_drill, "wire drill", &coop::dev::wire_drill::Thread, role);
    // The madness combat event: begun, fought and ended by every player, and joined.
    SpawnIfEnum(coop::config_registry::rows::madness_drill, "madness drill", &coop::dev::madness_drill::Thread, role);
    // The plain kerfur's wheel: dragged by it on either peer.
    if (coop::config::ResolveFlag(coop::config_registry::rows::kerfus_wheel_drill))
        coop::dev::kerfus_wheel_drill::Start();
    // The earth teleport: the host's black hole reaches a client's sky, and a joiner's at its ready edge.
    SpawnIfEnum(coop::config_registry::rows::sky_tp_drill, "sky tp drill", &SkyTpDrillThread, role);
    // The robot cleaner: the host runs it, a client's press is asked of the host, its copies follow the drive.
    SpawnIfEnum(coop::config_registry::rows::roomba_drill, "roomba drill", &RoombaDrillThread, role);
    // The walking mannequin's two-peer drill: armed by a value of the mannequin_drill row on both peers (`walker` or a red).
    if (coop::dev::mannequin_walker_drill::Armed()) {
        UE_LOGI("harness: mannequin_drill is a walker drill value (%s) -- spawning the mannequin drill thread", RoleStr(role));
        if (HANDLE h = ::CreateThread(nullptr, 0, &coop::dev::mannequin_walker_drill::Thread, nullptr, 0, nullptr)) ::CloseHandle(h);
    }
    // The ATV drill: each act a player does at an ATV, decided on the events of the host path, green and eleven reds.
    SpawnIfEnum(coop::config_registry::rows::atv_gate_drill, "ATV drill", &coop::dev::atv_gate_drill::Thread, role);
    // The ATV's riders: the driver's body and the host's kerfur on every peer, green and fifteen reds, three peers and a rejoin.
    SpawnIfEnum(coop::config_registry::rows::atv_riders_drill, "ATV riders drill", &coop::dev::atv_riders_drill::Thread, role);
    // The ATV's engine: the client drives, and the host's copy of the ATV must sound it from the seat to the dismount.
    SpawnIfEnum(coop::config_registry::rows::atv_engine_drill, "ATV engine drill", &coop::dev::atv_engine_drill::Thread, role);
    // An ATV's copy cut to its author's pose: it takes the author's motion and keeps none of its own.
    SpawnIfEnum(coop::config_registry::rows::atv_cut_drill, "ATV cut drill", &coop::dev::atv_cut_drill::Thread, role);
    // The ATV's passenger seats: the clients take the seats of an ATV the host drives, green and its reds.
    SpawnIfEnum(coop::config_registry::rows::atv_seat_drill, "ATV seat drill", &coop::dev::atv_seat_drill::Thread, role);
    SpawnIfEnum(coop::config_registry::rows::media_device_drill, "media device drill", &MediaDeviceDrillThread, role);
    // A light's and the hot plate's switch: the client's press is asked of the host, a joiner is sent every switch.
    SpawnIfEnum(coop::config_registry::rows::switch_drill, "switch drill", &SwitchDrillThread, role);
    // The butter churn: the client's crank, pour and take are asked of the host, which keeps the milk and the butter.
    SpawnIfEnum(coop::config_registry::rows::churn_drill, "churn drill", &ChurnDrillThread, role);
}

void SpawnMenuDrills() {
    // The lobby-facts drill's client: a peer at the main menu with no net role, which browses and joins by the master's list.
    SpawnIfEnum(coop::config_registry::rows::lobby_facts_drill, "lobby facts drill", &coop::dev::lobby_facts_drill::Thread,
                coop::net::Role::Client);
    // The native dialog kit's drill: a solo peer at the main menu opens each dialog, answers it by click and by key, then
    // loads the save and travels back to the menu with a dialog open.
    SpawnIfEnum(coop::config_registry::rows::native_dialog_drill, "native dialog drill", &coop::dev::native_dialog_drill::Thread,
                coop::net::Role::Client);
    // The report window's drill: a solo peer at the main menu opens it, types, saves and answers Could not connect.
    SpawnIfEnum(coop::config_registry::rows::report_window_drill, "report window drill", &coop::dev::report_window_drill::Thread,
                coop::net::Role::Client);
    // The Settings file dialog's drill: a solo peer at the main menu reviews a file the drill writes and answers the dialog.
    SpawnIfEnum(coop::config_registry::rows::settings_check_drill, "settings check drill", &coop::dev::settings_check_drill::Thread,
                coop::net::Role::Client);
    // The own skin drill's menu arm: the list and its pictures at the main menu.
    SpawnIfEnum(coop::config_registry::rows::own_skin_drill, "own skin drill", &coop::dev::own_skin_drill::Thread,
                coop::net::Role::Client);
    // A model file made into a skin of the player's folder, renamed and removed.
    SpawnIfEnum(coop::config_registry::rows::skin_import_drill, "skin import drill", &coop::dev::skin_import_drill::Thread,
                coop::net::Role::Client);
    // The chosen folder's drill: its arms at the main menu.
    SpawnIfEnum(coop::config_registry::rows::data_place_drill, "data place drill", &coop::dev::data_place_drill::Thread,
                coop::net::Role::Client);
    // The Skins screen's drill: its arms at the main menu.
    SpawnIfEnum(coop::config_registry::rows::skins_screen_drill, "skins screen drill", &coop::dev::skins_screen_drill::Thread,
                coop::net::Role::Client);
    // The drill of that screen's tab "Convert a model", and of the Settings row that opens it.
    SpawnIfEnum(coop::config_registry::rows::skins_convert_drill, "skins convert drill", &coop::dev::skins_convert_drill::Thread,
                coop::net::Role::Client);
    // The drill of its tab "Model catalog", against a server on the loopback.
    SpawnIfEnum(coop::config_registry::rows::catalog_drill, "catalog drill", &coop::dev::catalog_drill::Thread,
                coop::net::Role::Client);
}

}  // namespace harness::autotest
