// harness/harness.cpp -- the process boot (Start) and the scenario timeline: the boot-time config
// seeds, the identity load, the dev and test probes, and the per-scenario branch that either
// boots a story save into a session (play), stays at the native menu (menu, the shipped launch)
// or runs an autonomous derisk. The session lifecycle lives in harness/session_runtime.cpp.

#include "harness/harness.h"
#include "harness/hint_feed_wiring.h"
#include "harness/language_wiring.h"
#include "harness/browser_click_arm.h"
#include "harness/boot_selftests.h"

#include "harness/play_tick.h"
#include "harness/pump.h"
#include "harness/session_runtime.h"
#include "harness/world_boot.h"
#include "coop/session/rig_ready.h"
#include "coop/skin_file/skin_source.h"
#include "coop/skin_import/skin_import.h"

#include "harness/autotest.h"
#include "harness/autotest_dispatch.h"
#include "coop/config/config.h"
#include "harness/harness_diag.h"
#include "harness/screenshot.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/join_code_handoff.h"  // [dev] the env client's join by the host's code
#include "coop/dev/join_minimized_drill.h"  // [dev] minimizes the window at boot, before its first frame
#include "coop/dev/chat_drill.h"  // [dev] OnBoot: the readers of presented frames ask for them at boot
#include "coop/dev/show_census.h"  // [dev] OnBoot: its frame timing
#include "coop/dev/rows_drill.h"
#include "coop/dev/show_drill.h"   // [dev] OnBoot: the same
#include "coop/dev/backup_skin_drill.h"  // [dev] stages its pick before the skin is read
#include "coop/dev/own_skin_drill.h"     // [dev] and so does the own skin drill
#include "coop/dev/skin_import_drill.h"  // [dev] and the skin import drill
#include "coop/dev/server_skin_drill.h"  // [dev] and the server skin drill
#include "coop/dev/input_focus_probe.h"
#include "coop/dev/join_abort_drill.h"
#include "coop/dev/join_cover_drill.h"
#include "coop/dev/nameplate_probe.h"
#include "coop/dev/perf_probe.h"
#include "coop/dev/ragdoll_body_drill.h"
#include "coop/dev/skin_load_drill.h"
#include "coop/dev/guest_sets_drill.h"  // [dev] the guests' inventories drill, set up before a world loads
#include "coop/dev/object_index_probe.h"
#include "coop/dev/class_index_parity.h"
#include "coop/dev/tick_probe.h"
#include "coop/dev/worldless_frames.h"
#include "coop/dev/language_probe.h"  // [dev] what language the game runs in
#include "coop/dev/log_drill.h"  // [dev] the two-process log drill
#include "coop/mod_environment/mod_environment.h"  // Run: the census of the other mods, at boot
#include "coop/mod_environment/mods_notice.h"  // Install: the other mods beside ours, told once per set
#include "coop/input/game_window_proc.h"
#include "coop/input/input_owner.h"
#include "coop/element/world_end.h"  // Install, posted at boot
#include "coop/items/signal_module.h"  // Install: our item's row
#include "coop/items/walkie_item.h"  // Install: our item's rows
#include "coop/props/constraint_ties.h"  // Install, posted at boot
#include "coop/props/prop_key_index.h"  // Install, posted at boot
#include "coop/save/join_window_baseline.h"
#include "coop/save/save_transfer.h"
#include "coop/custom_picture/custom_picture.h"
#include "coop/printer_model/printer_model.h"
#include "coop/server_skins/server_skins.h"
#include "coop/object_content/content.h"  // the object-content lane
#include "coop/save/save_transfer_selftest.h"
#include "coop/dev/pile_orphan_drill.h"  // the orphan drill's signal clock, started at boot
#include "coop/dev/pile_twin_drill.h"  // the pile twin drill's clock and red, set at boot
#include "coop/dev/building_join_drill.h"  // the building join drill's signal clock, started at boot
#include "coop/dev/wa_keep_drill.h"  // the keep drill's signal clock, started at boot
#include "coop/dev/host_keep_drill.h"  // the host-keeps drill's signal clock, started at boot
#include "coop/dev/building_state_drill.h"  // the building state drill's signal clock and mark op
#include "coop/dev/seams_drill.h"  // the seams drill's subscribers, taken at boot
#include "coop/dev/mic_toy_drill.h"
#include "coop/dev/toy_voice_drill.h"
#include "coop/dev/spawn_npc.h"
#include "coop/dev/world_first_check.h"
#include "coop/session/teleport_client.h"
#include "coop/player/players_registry.h"
#include "coop/config/config.h"
#include "coop/build_trust/build_trust.h"   // PublishClaim
#include "coop/config/config_review.h"      // RunBootSweep, the settings check
#include "coop/mod_data/legacy_note.h"      // the old-place notices, the empty-folder warning
#include "coop/net/master_slots.h"         // the master list and the chosen slot
#include "coop/net/peer_identity.h"        // the durable Ed25519 identity
#include "coop/net/announce_facts.h"       // the facts the host tells the master, wired at boot
#include "coop/net/player_limit.h"         // the host's player-limit row, mirrored for the net thread
#include "coop/player/local_body.h"         // SetInitialSkin
#include "coop/text/utf8_codec.h"
#include "coop/session/session_manager.h"
#include "coop/player/nameplate.h"
#include "coop/player/nick_color.h"
#include "coop/permissions/rights_told.h"
#include "coop/player/plate_right.h"
#include "coop/player/profile_world_saves.h"
#include "coop/cheats/world_cheats.h"  // Install: whether cheats are on, followed from boot
#include "coop/comms/ping.h"
#include "coop/catalog_cache/catalog_cache.h"
#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/policy.h"
#include "coop/content_store/content_store.h"
#include "coop/player/roster.h"
#include "coop/voice/voice_chat.h"
#include "coop/net/session.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_code.h"  // Install: the host's join code state follows the announcer's list
#include "coop/dev/host_code_drill.h"  // [dev] the host code drill
#include "coop/dev/host_tools_drill.h"  // [dev] the Tools window drill
#include "coop/dev/mods_drill.h"  // [dev] the other-mods drill
#include "coop/dev/object_labels_drill.h"  // [dev] the object labels drill
#include "coop/dev/mute_drill.h"  // [dev] the mute drill
#include "coop/dev/radio_rule_drill.h"  // [dev] the radio rule drill
#include "coop/language/language_choice.h"  // Start: the language chosen at boot and followed after
#include "coop/session/host_intent.h"
#include "coop/session/host_start.h"   // DerivedName, HostFromEnv
#include "coop/session/server_settings_sync.h"
#include "coop/session/shutdown.h"
#include "l10n/l10n.h"
#include "l10n/sink_log.h"
#include "coop/dev/dev_gate.h"
#include "ui/window_filter.h"
#include "ui/chat/chat_bar.h"
#include "coop/session/session_ended.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/identity_notice.h"
#include "ui/data_place_dialogs.h"
#include "ui/multiplayer_menu.h"
#include "ui/event_binds.h"
#include "ui/mod_keys.h"
#include "ui/screenshot_key.h"
#include "ui/pause_players/pause_players.h"
#include "ui/skins_screen/skins_screen.h"
#include "ui/native_surface.h"
#include "ui/content_offer_dialog.h"
#include "ui/bug_report_window.h"
#include "ui/end_reason_dialog.h"
#include "ui/game_build_dialog.h"
#include "ui/settings_check_dialog.h"
#include "ui/net_stats_panel.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/host_tools/spawn_menu_tools.h"
#include "coop/dev/menu_proceed.h"
#include "coop/dev/save_probe.h"
#include "coop/dev/native_ui_probe.h"
#include "coop/model_catalog/model_catalog.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/save_level.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"  // ModDataDir, named at boot
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cwctype>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace harness {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;

namespace cfg = coop::config;

// The diagnostic dumps (Report, DumpComponents, DumpLiveWidgets, DumpParams) live in
// harness/harness_diag.cpp, in scope here unqualified.
using namespace harness::diag;

// Posts a task to the game thread.
void Post(GT::Task t) { GT::Post(std::move(t)); }

// [dev] menu_autoload's worker: the menu launch's load, off the timeline thread so the play loop
// runs through it. It ends on the world, not on a budget -- BootStorySaveBlocking polls until the
// engine takes the open or its own ~120 s cap expires, and the milestone is only said on success.
DWORD WINAPI MenuAutoloadThread(LPVOID) {
    if (world_boot::BootStorySaveBlocking())
        coop::rig_ready::Say("solo-world");
    else
        UE_LOGW("harness: [dev] menu_autoload never reached gameplay");
    return 0;
}

// The background timeline: sleeps for pacing, and every engine touch is posted to the game
// thread.
DWORD WINAPI TimelineThread(LPVOID param) {
    const std::string scenario = *static_cast<std::string*>(param);
    delete static_cast<std::string*>(param);

    UE_LOGI("harness: timeline start, scenario='%s'", scenario.c_str());

    // A fresh install seeds the multivoid.ini skeleton before anything reads or writes the file
    // this launch: absent-only, atomic.
    cfg::EnsureIniSkeleton();
    // The mod's data folder, said once: missing (a session on defaults that saves nothing), and the
    // ini or its example left beside the exe by an older build, which nothing reads now. After the
    // seeder, so none of its early returns skips them.
    coop::legacy_note::WarnIfNoDataFolder();
    coop::legacy_note::Once(coop::legacy_note::LegacyFile::Ini, L"multivoid.ini");
    coop::legacy_note::Once(coop::legacy_note::LegacyFile::IniExample, L"multivoid.ini.example");
    // multivoid.ini.example regenerates beside multivoid.ini, every key with its description, default and
    // env twin; deterministic, compare-first, fail-soft, and never read back.
    cfg::GenerateExampleCatalog();
    // Stored values a shipped bug wrote are retired (config.h): exact-match, one-shot, and before
    // anything reads the rows it touches.
    cfg::MigrateRetiredIniValues();
    // Every row a layer supplied, with the value as resolved and the layer that won. It runs
    // after the skeleton, the catalog and the retirement above, so it reports the file those left
    // behind; a drill waits on it to prove the run is measuring the configuration it asked for.
    cfg::ReportEffectiveConfig();
    // The master list and the chosen slot, read from the file the steps above left (every master
    // contact reads them), before any browser action can fire.
    coop::net::master_slots::Init();
    // The local nickname from config (the env twin, the ini, the registry default), so the browser
    // shows the current name; the browser value wins at session start.
    {
        // session_manager holds UTF-8 (the browser's InputText writes it), so the seed encodes
        // rather than narrows: a narrowing loop here once turned a Cyrillic name into question
        // marks before the sanitiser or the wire saw it, and every downstream fix looked as if it
        // had not worked.
        coop::session_manager::SetNickname(coop::text::ToUtf8(cfg::ReadNickname()));
    }
    boot_selftests::Run();  // before the key is read
    // Which data layout these bytes keep and where the mod's data folder is: the line a rig run reads
    // to know the bytes it is measuring (dl2: everything the mod keeps for itself is in the mod folder;
    // beside the exe stay the logs, the reports and what a player authors).
    UE_LOGI("data: layout dl2, folder %ls", ue_wrap::paths::ModDataDir().empty()
                                              ? L"(none)" : ue_wrap::paths::ModDataDir().c_str());
    // The durable player identity: an Ed25519 keypair whose public key is the network identity and
    // whose 32-character guid (the key of the host-side inventory) is derived from it, replacing an
    // ini value the peer chose for itself and every host believed (coop/net/peer_identity.h).
    // Loaded at boot, so a failure is visible before any session.
    if (!coop::net::peer_identity::Load()) {
        UE_LOGE("harness: no durable identity could be established -- coop sessions "
                "will refuse to start (see the peer_identity log line above)");
    } else if (const auto key = coop::net::peer_identity::LocalKeyHealth();
               key.trouble != coop::net::peer_identity::KeyTrouble::None) {
        ui::identity_notice::Tell(key.trouble == coop::net::peer_identity::KeyTrouble::Unsaved, key.where);
    }
    // The persisted body skin; local_body owns it and the Join reads it from there.
    coop::dev::backup_skin_drill::StageAtBoot();  // [dev] writes the drill's pick before it is read
    coop::dev::own_skin_drill::StageAtBoot();     // [dev] puts the drill's files and pick there before they are read
    coop::dev::server_skin_drill::StageAtBoot();  // [dev] the same for the server skin drill's
    coop::dev::skin_import_drill::StageAtBoot();  // [dev] and a shipped pick for the skin import drill
    const std::string skin = cfg::ReadPlayerSkin();
    coop::local_body::SetInitialSkin(skin, cfg::ReadBackupSkin(skin));
    // The boot file-versus-schema sweep, after the mints above so the post-mint file is what is
    // reviewed; it never rewrites. The Settings file dialog then says the findings at the main menu.
    coop::config_review::RunBootSweep();
    ui::settings_check_dialog::Arm();
    // What this process says about its build, made now that the settings are readable and before anything hosts,
    // joins or lists.
    coop::build_trust::PublishClaim();

    // The census of the other mods in this process: file-system reads, posted so a slow disk cannot
    // stall the boot thread. Above the scenario branch, since every scenario reaches this line;
    // inside the autotest branch it never ran for a real player, and its own verification could not
    // see that.
    Post([] { coop::mod_environment::Run(); });

    // The lobby heartbeat's sources (the player count, the players' links), here for the same reason:
    // the scenarios that announce a lobby do not agree on where, and an install in any one of them is
    // missed by the others. Ordered before every announce site, so the heartbeat worker never reads a
    // pointer before it is written.
    session_runtime::InstallLobbyHeartbeatSources();
    // The test variables that do what a click in the multiplayer menu does fire here, once what a click
    // finds ready is: the master list, the nickname seed and the identity above.
    browser_click_arm::FireFromEnv();

    // [dev] two processes of one install keep separate logs (log_drill=1): files only, on every boot path.
    coop::dev::log_drill::RunOnce();
    const bool storyBoot = (scenario == "play");
    const bool menuMode  = (scenario == "menu");
    if (storyBoot) {
        // Widgets sampled across the first seconds, catching the OMEGA warning gate before gameplay
        // opens: an autotest diagnostic that logs thousands of lines and saturates the task pump,
        // so never on the native menu path (it delayed the menu by 20 s once).
        for (int k = 0; k < 7; ++k) {  // about 2.8 s of coverage
            Post([k] { UE_LOGI("widgets: == intro dump pass %d ==", k); DumpLiveWidgets(); });
            ::Sleep(400);
        }
    } else if (menuMode) {
        ::Sleep(1500);  // the native menu boot: a brief settle, then RunPlayLoop
    } else {
        ::Sleep(8000);  // the other scenarios: let the engine init
    }
    Post([] { Report("menu"); });
    // The param-offset validator (scenario paramdump): a UFunction's property layout, to check
    // against the known signature on a new function or game build.
    if (scenario == "paramdump") {
        Post([] {
            DumpParams(L"Actor", L"K2_SetActorLocation");
            DumpParams(L"GameplayStatics", L"BeginDeferredActorSpawnFromClass");
            DumpParams(L"GameplayStatics", L"FinishSpawningActor");
        });
    }

    const bool wantGameplay = (scenario == "newgame" || scenario == "orphan" ||
                               scenario == "skin" || scenario == "show" ||
                               scenario == "play");
    // The autonomous scenarios boot to the menu, then `open` gameplay and wait; the story-boot
    // scenario loads through LoadStorySave in its own branch.
    if (wantGameplay && !storyBoot) {
        ::Sleep(4000);
        Post([] {
            UE_LOGI("harness: skip-to-gameplay (loadLevel %ls)", P::name::GameplayLevel);
            ue_wrap::save_level::OpenLevelAsTheGameDoes(P::name::GameplayLevel);
        });
        ::Sleep(25000);  // the level load and BeginPlay
        Post([] { Report("post-load"); });
    }
    // No in-game HighResShot: its toast distracts a hands-on tester; autonomous captures use the
    // external window capture.

    if (scenario == "orphan") {
        // The orphan derisk: spawn a second mainPlayer_C through our own call path, confirm the
        // count goes from one to two, drive it by absolute teleport, then soak.
        ::Sleep(2000);
        Post([] { Report("pre-spawn"); });
        Post([] {
            UE_LOGI("harness: === spawn coop::RemotePlayer (2nd mainPlayer_C) ===");
            coop::puppet_drive::Puppet(1).Spawn();
        });
        ::Sleep(2000);
        Post([] { Report("post-spawn"); });
        Post([] {
            if (coop::puppet_drive::Puppet(1).valid()) {
                ue_wrap::FVector p{};
                const bool pRead = coop::puppet_drive::Puppet(1).TryGetLocation(p);
                UE_LOGI("harness: orphan post-spawn pos=(%.0f,%.0f,%.0f)%s", p.X, p.Y, p.Z, pRead ? "" : " (unread)");
            }
        });

        // The pose drive: the orphan teleported in +X steps, read back each time.
        for (int i = 1; i <= 5; ++i) {
            ::Sleep(3000);
            Post([i] {
                if (!coop::puppet_drive::Puppet(1).valid()) { UE_LOGW("harness: drive %d -- no orphan", i); return; }
                ue_wrap::FVector p{};
                if (!coop::puppet_drive::Puppet(1).TryGetLocation(p)) {
                    UE_LOGW("harness: drive %d -- the orphan's location could not be read", i);
                    return;
                }
                p.X += 150.f;
                const bool ok = coop::puppet_drive::Puppet(1).SetLocation(p);
                ue_wrap::FVector got{};
                const bool gotRead = coop::puppet_drive::Puppet(1).TryGetLocation(got);
                UE_LOGI("harness: drive step %d set X=%.0f ok=%d -> read (%.0f,%.0f,%.0f)%s",
                        i, p.X, ok, got.X, got.Y, got.Z, gotRead ? "" : " (unread)");
            });
        }

        ::Sleep(5000);
        Post([] { Report("post-drive soak"); });
        UE_LOGI("harness: ==== AUTONOMOUS ORPHAN TIMELINE DONE ====");
    } else if (scenario == "play") {
        // The hands-on test, in story mode. The net role first: an env client no longer boots its
        // own world but takes the same save-transfer join as the browser (connect at the menu,
        // download the host's save, load that world); the host and a solo run auto-load their story
        // save here.
        bool netEnabled = false;
        const coop::net::Config netCfg = cfg::ReadNetConfig(netEnabled);
        const bool saveTransferClient =
            netEnabled && netCfg.role == coop::net::Role::Client;
        // [dev] client_world_first: such a client first stands in a world of its own, then joins
        // from inside it; the boot fact below stays false, so its join is the menu join. A world
        // that never came up ends the run by name: its join would start at the menu and pass
        // without ever starting inside a world.
        const bool worldFirst = saveTransferClient &&
                                coop::config::ResolveFlag(::coop::config_registry::rows::client_world_first);
        if (!saveTransferClient || worldFirst) {
            const bool booted = world_boot::BootStorySaveBlocking();
            if (worldFirst && !booted)
                UE_LOGE("harness: client_world_first found no world of its own to stand in -- FAIL");
            if (worldFirst && booted) Post([] { coop::dev::world_first_check::Arm(); });
        }
        // With a configured net role the puppet is network-driven and our pose is sent; otherwise
        // the puppet is a static local one.
        if (netEnabled) {
            // The autotest positioning, shared by both arms: a host runs it before Start (the first
            // pose packet already carries the pose); a save-transfer client would run it after its
            // world exists.
            auto runAutotestTeleport = [&] {
            // With VOTVCOOP_AUTOTEST_X/Y/Z (and YAW, PITCH) set, the local pawn is placed and aimed
            // at the role-specific pose so each test instance's screenshot sees the other's puppet;
            // once, post-load, before the session starts.
            const std::string xs = cfg::ReadEnv("VOTVCOOP_AUTOTEST_X");
            const std::string ys = cfg::ReadEnv("VOTVCOOP_AUTOTEST_Y");
            const std::string zs = cfg::ReadEnv("VOTVCOOP_AUTOTEST_Z");
            if (!xs.empty() && !ys.empty() && !zs.empty()) {
                const float ax = static_cast<float>(std::atof(xs.c_str()));
                const float ay = static_cast<float>(std::atof(ys.c_str()));
                const float az = static_cast<float>(std::atof(zs.c_str()));
                const std::string yaws   = cfg::ReadEnv("VOTVCOOP_AUTOTEST_YAW");
                const std::string pitchs = cfg::ReadEnv("VOTVCOOP_AUTOTEST_PITCH");
                const float ayaw   = yaws.empty()   ? 0.f : static_cast<float>(std::atof(yaws.c_str()));
                const float apitch = pitchs.empty() ? 0.f : static_cast<float>(std::atof(pitchs.c_str()));
                // Through teleport_client::ApplyLocally, VOTV's own teleportWObackrooms, which the
                // movement component's constraints do not undo the way they undo K2_TeleportTo. The
                // retry loop covers the first ticks before the local player exists; once it does,
                // the teleport sticks.
                const ue_wrap::FVector target{ax, ay, az};
                bool teleported = false;
                for (int attempt = 0; attempt < 50 && !teleported; ++attempt) {
                    auto okFlag = std::make_shared<std::atomic<int>>(0);  // 0=pending,1=ok,2=nope
                    Post([ax, ay, az, ayaw, apitch, target, okFlag] {
                        void* local = coop::players::Registry::Get().Local();
                        if (!local) { okFlag->store(2); return; }
                        coop::teleport_client::ApplyLocally({ax, ay, az, apitch, ayaw, 0.f});
                        ue_wrap::FVector cur{};
                        const bool curRead = ue_wrap::engine::TryGetActorLocation(local, cur);   // unread: not settled
                        const float dx = cur.X - target.X, dy = cur.Y - target.Y, dz = cur.Z - target.Z;
                        const bool ok = curRead && std::fabs(dx) < 200.f && std::fabs(dy) < 200.f && std::fabs(dz) < 200.f;
                        okFlag->store(ok ? 1 : 2);
                    });
                    while (okFlag->load() == 0) ::Sleep(2);
                    teleported = (okFlag->load() == 1);
                    if (!teleported) ::Sleep(100);
                }
                Post([ax, ay, az, ayaw, apitch, teleported] {
                    void* local = coop::players::Registry::Get().Local();
                    ue_wrap::FVector cur{};
                    const bool curRead = local && ue_wrap::engine::TryGetActorLocation(local, cur);
                    UE_LOGI("autotest teleport: target=(%.0f,%.0f,%.0f) yaw=%.1f pitch=%.1f "
                            "-> actual=(%.0f,%.0f,%.0f)%s settled=%d",
                            ax, ay, az, ayaw, apitch, cur.X, cur.Y, cur.Z, curRead ? "" : " (unread)",
                            teleported ? 1 : 0);
                });
                ::Sleep(100);
            }
            };  // runAutotestTeleport
            // A client never teleports to a fixed checkpoint: coop/session/join_placement places its
            // first body of the session (the profile's pose, the start point,
            // or the host's position under join_at_host).
            if (!saveTransferClient) {
                runAutotestTeleport();
                // The env host is a real master-announced game, hidden from the public list (the
                // heartbeat live, the test lobby never in the browser), started the menu host's way:
                // announce, then start from the answer. The start is queued, and RunPlayLoop below
                // drains it on its first pass.
                const std::string w = cfg::ResolveString(coop::config_registry::rows::save);
                coop::host_start::HostFromEnv(
                    coop::host_start::DerivedName(), w, netCfg);
            } else {
                // The env client goes through the same session_manager door as the browser: the
                // connect raises the join cover and queues the start, and RunPlayLoop (entered with
                // not booted into gameplay) drains it through the one menu-mode join branch. It dials
                // the way its topology says: unconditionally direct, a P2P client silently
                // connected over IP, and the P2P smoke proved only the host half. A client given a
                // hand-off file joins by the host's game code instead, through the same door the
                // Join by code window uses.
                if (coop::dev::join_code_handoff::DialFromFile()) {
                    // The code door answers for itself, with its verdict.
                } else if (netCfg.topology == coop::net::Topology::P2P) {
                    if (!coop::session_manager::ConnectP2PDirect(netCfg.hostIdentity,
                                                                 netCfg)) {
                        UE_LOGW("harness: env P2P connect to '%s' rejected",
                                netCfg.hostIdentity.c_str());
                    }
                } else {
                    char hostPort[64];
                    std::snprintf(hostPort, sizeof(hostPort), "%s:%u",
                                  netCfg.peerIp.empty() ? "127.0.0.1" : netCfg.peerIp.c_str(),
                                  static_cast<unsigned>(netCfg.port));
                    if (!coop::session_manager::ConnectDirect(hostPort)) {
                        UE_LOGW("harness: env ConnectDirect('%s') rejected",
                                ue_wrap::log::Addr(hostPort).c_str());
                    }
                }
            }

        } else if (coop::config::ResolveFlag(::coop::config_registry::rows::static_2nd_player)) {
            // An opt-in dev aid ([dev] static_2nd_player=1): a static slot-1 puppet for solo visual
            // tests. Off by default: it would collide with a browser-hosted session's slot-1
            // network puppet (pose-driven but never in the roster), and a solo game should show no
            // phantom player.
            session_runtime::SpawnSecondPlayerWhenReady();
        }

        // The autotest dispatch: each VOTVCOOP_RUN_*_TEST worker whose env flag is set (each
        // self-gates on role). Outside the net-role branch: inside it, an env-gated test could run
        // only in a launch with a session, and the routines documented as solo (the menu-travel
        // probe, the ragdoll spawn probe, the death instrument that must run sessionless) were
        // silently unreachable, reporting INCONCLUSIVE with no line saying why.
        harness::autotest::SpawnEnvGatedTests(netCfg.role);

        UE_LOGI("harness: ==== PLAY READY ====");
        ue_wrap::log::Flush();  // the boot sequence lands on disk
        // The one play loop, env- or browser-driven. A host or solo run booted straight into
        // gameplay; a save-transfer client is at the menu, and its queued connect must hit the
        // menu-mode branch.
        session_runtime::RunPlayLoop(/*bootedIntoGameplay=*/!saveTransferClient);
    } else if (scenario == "show") {
        // The autonomous visual confirm: spawn the puppet in front, hold idle, then drive a walk
        // speed to confirm the AnimBP animates from the variable writes. It does not exercise the
        // receiver's interpolation (each pose here snaps or has no positional delta); the
        // two-process LAN test does.
        ::Sleep(2000);
        Post([] {
            UE_LOGI("show: === spawn skin-puppet ===");
            coop::puppet_drive::Puppet(1).Spawn();
        });
        ::Sleep(3000);
        Post([] {
            if (!coop::puppet_drive::Puppet(1).valid()) { UE_LOGW("show: no puppet"); return; }
            ue_wrap::FVector at{};
            if (!coop::puppet_drive::Puppet(1).TryGetLocation(at)) { UE_LOGW("show: the puppet's location could not be read"); return; }
            UE_LOGI("show: drive WALK in place (speed=200) to test AnimBP locomotion");
            // The same location and yaw with the speed bumped: the first SetTargetPose since spawn
            // snaps, then Tick applies.
            coop::net::PoseSnapshot s{};
            s.x = at.X; s.y = at.Y; s.z = at.Z; s.speed = 200.f;
            s.healthFrac = s.foodFrac = s.sleepFrac = 255;   // a full bar, as a real pose carries until the save resolves
            coop::puppet_drive::Puppet(1).SetTargetPose(s);
            coop::puppet_drive::Puppet(1).Tick();
        });
        ::Sleep(4000);
        Post([] {
            ue_wrap::FVector at{};
            if (!coop::puppet_drive::Puppet(1).TryGetLocation(at)) return;
            coop::net::PoseSnapshot s{};
            s.x = at.X; s.y = at.Y; s.z = at.Z;
            s.healthFrac = s.foodFrac = s.sleepFrac = 255;
            coop::puppet_drive::Puppet(1).SetTargetPose(s);
            coop::puppet_drive::Puppet(1).Tick();
            UE_LOGI("show: back to idle (speed=0)");
        });
        UE_LOGI("harness: ==== SHOW DONE ====");
    } else if (scenario == "skin") {
        // The visible-body inspection: the components of the local pawn and of a spawned orphan,
        // and the SuperStruct offset probe.
        ::Sleep(2000);
        Post([] {
            R::DebugProbeSuperStructOffset();
            void* local = coop::players::Registry::Get().Local();
            DumpComponents("local mainPlayer_C", local);
            coop::puppet_drive::Puppet(1).Spawn();
        });
        ::Sleep(2000);
        Post([] { DumpComponents("orphan mainPlayer_C", coop::puppet_drive::Puppet(1).actor()); });
        UE_LOGI("harness: ==== SKIN INSPECT DONE ====");
    } else if (scenario == "newgame") {
        ::Sleep(5000);
        Post([] { Report("post-shot"); });
        UE_LOGI("harness: ==== AUTONOMOUS NEWGAME TIMELINE DONE ====");
    } else if (scenario == "menu") {
        // The native launch (no test env, so the scenario defaults to menu): VOTV's own main menu,
        // where the Join a game button drives coop, and no auto-load into gameplay (a test-only
        // behaviour). RunPlayLoop drains browser-initiated sessions and keeps the shutdown hooks
        // live at the menu; the coop observers install when a session starts.
        UE_LOGI("harness: ==== MENU mode (native launch) -- Join a game button drives coop ====");
        ue_wrap::log::Flush();  // the boot sequence lands on disk
        // [dev] menu_autoload=1, TEST ONLY: the save load a player reaches through the menu's own
        // Load button, issued on a worker so the play loop below is ALREADY ticking when the world
        // comes up -- what this exists to measure happens during the load, and a load issued before
        // the loop would be watched by nothing. No clock: BootStorySaveBlocking re-issues its open
        // until one takes, which is the wait, and the content-warning screen does not block it.
        if (cfg::ResolveFlag(coop::config_registry::rows::menu_autoload)) {
            UE_LOGW("harness: [dev] menu_autoload=1 -- loading the '%s' slot from the menu",
                    cfg::ResolveString(coop::config_registry::rows::save).c_str());
            if (HANDLE t = ::CreateThread(nullptr, 0, MenuAutoloadThread, nullptr, 0, nullptr))
                ::CloseHandle(t);
        }
        harness::autotest::SpawnMenuDrills();
        session_runtime::RunPlayLoop(/*bootedIntoGameplay=*/false);
    } else {
        UE_LOGI("harness: scenario '%s' -- no automatic actions", scenario.c_str());
    }
    return 0;
}

}  // namespace

void Start() {

    // Who owns a typed key. Only the input-mode seam installs here, and it installs HERE rather
    // than on the module's own first tick because that tick begins after the game has already
    // entered a world and spoken the verb this seam listens for; a host that missed it scanned
    // every UObject once a second for the whole session.
    coop::input::input_owner::Init();

    // The drills' pointer detours (a no-op unless [dev] drill_cursor=1), at boot: a detour goes in with every thread of the
    // process stopped, which has taken up to 18 s, and inside a session that drops the connection.
    GT::Post([] { coop::dev::drill_cursor::EnsureInstalled(); });

    // The spawn menu on its own key where the game does not open it (the Tools window's switch).
    ui::host_tools::spawn_menu_tools::Install();

    // The pile orphan drill's peer-signal clock, at boot: the host writes its staging signal when the joiner's
    // world is cut, before the joiner has a pawn, and the helper takes only a signal written after its Begin.
    coop::dev::pile_orphan_drill::Init();
    coop::dev::pile_twin_drill::Init();  // [dev] the same clock for the pile twin drill, and its red
    // The seams drill's five subscribers, on the first game-thread task, after the startup world's tick and before any
    // save loads, so the profile store's first call in the host's world is counted (a no-op unless seams_drill is set).
    GT::Post([] { coop::dev::seams_drill::Subscribe(); });
    // The repeater toy drills' guard and watches, before any save loads (a no-op unless one of their rows is set).
    GT::Post([] { coop::dev::mic_toy_drill::Arm(); coop::dev::toy_voice_drill::Arm(); });

    // The building join drill's peer-signal clock, at boot, for the same reason: the host leaves its signal when the
    // rejoiner's world is cut.
    coop::dev::building_join_drill::Init();
    coop::dev::wa_keep_drill::Init();  // the keep drill's signal clock, at boot: the host's word is read by the rejoined client
    coop::dev::host_keep_drill::Init();  // the host-keeps drill's signal clock, at boot: the host's word is read by the rejoined client
    coop::dev::building_state_drill::Init();  // the same, and the wire kind's mark op

    // The other dev features (restore vitals, teleport clients, the position and camera overlay,
    // spawn NPC) are driven from the host's own screens; their SetSession calls ran above.

    // The developer switch, read once at boot (coop/dev/dev_gate DevKeysOn): the Tools window shows its developer
    // controls by it.
    coop::dev_gate::ReadDevKeys();
    // The save transfer's type on the bulk transfer, its boot selftest, and a sweep of stale crash-leftover zcoop_ slots
    // (age-gated, never a running process's).
    coop::save_transfer::Install(&session_runtime::Session());
    coop::save_transfer::RunSelftest();  // before any join arms the client: it drives the sink and resets it
    coop::object_content::Install(&session_runtime::Session());  // the Picture type's sink; its kinds register from their own Install
    coop::profile_world_saves::Install(&session_runtime::Session());  // the guests' stored inventories follow every world save
    coop::custom_picture::Install();  // the host's custom pictures: their file kind and their content policy
    coop::printer_model::Install();  // the printer's models: their file kind, and what dead processes left of them
    coop::server_skins::Install();  // the skin file the host wears: its file kind and what the body code asks
    coop::join_window_baseline::Install(&session_runtime::Session());
    // The SaveGames directory the engine names is asked once, on the game thread, and every other thread (the bulk worker that
    // stages a received save, the session-start backup) reads the kept answer; the sweep is posted behind that ask.
    ue_wrap::game_thread::Post([] {
        coop::legacy_note::NoteSavesFolder(ue_wrap::save_browser::SaveGamesDir());
        coop::save_transfer::CleanupStaleSlotsAtBoot();
    });
    // The roster reads this session.
    coop::roster::SetSession(&session_runtime::Session());
    // The host intent asks whether a session runs when its world is ready.
    coop::host_intent::SetSession(&session_runtime::Session());
    // And the frame's pump, for the same reason and in the same place: it is handed the session and the
    // play loop's body rather than reaching back into the lifecycle driver.
    pump::Start(&session_runtime::Session(), &play_tick::Run);
    // The prop key index's watches and object-index listener, on the first game-thread task, so whether they
    // were taken is known before any session can start (coop::host_state::SubstrateRefusal reads it);
    // the frame tail drives their names on after.
    GT::Post([] { coop::prop_key_index::Install(); });
    // A world's end gives its local prop rows and their ids back, session or none, so it is heard from the first one.
    GT::Post([] { coop::element::world_end::Install(); });
    // Our item's rows, before the first world reads the item tables; the frame tail asks again while they are owed.
    GT::Post([] { coop::walkie_item::Install(); });
    GT::Post([] { coop::signal_module::Install(); });
    // The constraint ties' two native patches, on in the mod's first frame, after the startup world and before any
    // save loads (a host loads its save before its session starts, and the saved nails' ties are built by that load); the frame tail drives them on until both are live.
    GT::Post([] { coop::constraint_ties::Install(); });
    // A config change's subscribers run on the game thread.
    cfg::SetNotifier([](std::function<void()> task) { GT::Post(std::move(task)); });
    // The persisted nameplate pref (absent = visible), read by the Join's prefs byte.
    coop::nameplate::SetInitialLocalVisible(cfg::ResolveFlag(coop::config_registry::rows::nameplate));
    // The persisted nick colour (ini nick_color=RRGGBB); nick_color owns the parse.
    coop::nick_color::SetInitialLocalFromIniHex(cfg::ResolveString(coop::config_registry::rows::nick_color));
    // The modules that follow a config row subscribe once, here, before any pane draws; the
    // nameplate and nick-colour seeds above have read their rows, the two flag modules load theirs
    // on first use, the voice module reads its rows when a session's Install opens the devices, and
    // every later set reaches all of them through these subscriptions (the player limit reads its
    // row here, before any lobby announces). The host's server-scope sender follows the replicated
    // rows the same way, and its session handle and stop listener are bound first, because the first
    // session start on the TimelineThread reads them.
    coop::nameplate::SubscribeRow();
    coop::nick_color::SubscribeRow();
    coop::content_policy::Init();  // the servers this client answered for, and the row that decides what it takes of their content
    coop::shutdown::AtShutdown(&coop::model_catalog::Stop);
    coop::content_store::AlsoEmpty(&coop::catalog_cache::DeleteOwn);  // before the Init that empties a folder left behind
    coop::content_fetch::Init();   // the files kept of what servers sent: the scan begins
    ui::net_stats_panel::SubscribeRow();
    coop::voice_chat::SubscribeRows(session_runtime::Session());
    coop::ping::SubscribeRows();  // before the window filter, which asks for the ping's key on every press
    ui::mod_keys::SubscribeRows();  // and for the chat, menu and screenshot keys
    ui::mod_settings::InstallCheatKeys();  // what says, in the main menu, whether the cheats' keys hold
    ui::mod_settings::InstallProfile();    // the skin rows follow the skin folder
    ui::mod_keys::SetBindProbe(&ui::event_binds::SavedBindOnKey);  // a bind on a key takes its press: no sentence names it
    coop::net::player_limit::Init();
    coop::net::announce_facts::Install();  // the lobby's facts: the roster's events and the rows the host tells the master
    coop::dev::join_code_handoff::Install();  // [dev] the host's held code to the rig's file, a code join's end to its verdict
    coop::host_code::Install();  // the host's join code as one state: the page and the notices follow it
    coop::dev::host_code_drill::Install();  // [dev] k2_drill: subscribes to host_code's lists when the row names an arm
    coop::dev::mods_drill::Install();  // [dev] mods_drill: subscribes before the notice, which its row reset must precede
    coop::mods_notice::Install();  // the other mods beside ours, told in the game's hint feed once per set
    coop::skin_file::InstallSkinSource();  // the player's own skin files, asked through coop/player/file_skin_source
    coop::skin_import::Install();          // the orders on those files wait for a walk of the folder
    GT::Post([] { harness::hint_feed_wiring::Install(); });   // the hint feed's chat sink, world context and switches: game-thread state, wired before its first line
    coop::server_settings_sync::BindSession(session_runtime::Session());
    coop::server_settings_sync::SubscribeRows();
    // The interface language, chosen before the first native screen is built and again at each later pick: the selftest
    // first, pure, then the choice (coop/language). What this thread reads before an `auto` choice is made is English.
    l10n::RunSelftest(cfg::ResolveFlag(coop::config_registry::rows::l10n_selftest_red));
    if (cfg::ResolveFlag(coop::config_registry::rows::l10n_bare_zh_red)) l10n::DevKeepBareZh();
    harness::language_wiring::Install();   // the standing surfaces, told when the language changes
    coop::language_choice::Start();
    coop::dev::language_probe::AtBoot();   // [dev] the game's language on the game thread, beside the choice just made
    if (cfg::ResolveFlag(coop::config_registry::rows::l10n_sink_log)) {
        GT::Post([] { l10n::sink_log::Enable(); });   // it names the locale in force, so behind the catalogue
        ue_wrap::engine::SetTextSinkObserver(&l10n::sink_log::ObserveWide);
    }
    ui::screenshot_key::SetShooter(&screenshot::CaptureInBackground);  // the screenshot key's picture is taken here
    // Before the first subclass of the window: the native screens' keys and the chat key go through this filter.
    ui::window_filter::Init();
    // The chat's typing bar holds a session's text, so it closes when the session ends (coop::session_ended).
    coop::session_ended::surfaces.Add(&ui::chat_bar::Close);
    if (coop::config::ResolveFlag(::coop::config_registry::rows::voice_nomic_drill))
        coop::voice_chat::DrillNoMicrophone(true);   // [dev] before the voice devices first start
    // [dev] Each reader of presented frames that is on asks for them; the first ask hooks the engine's present, so a
    // run with no reader on has no present hook.
    coop::dev::perf_probe::OnBoot();
    coop::dev::worldless_frames::OnBoot();
    coop::dev::input_focus_probe::OnBoot();
    coop::dev::join_cover_drill::OnBoot();
    coop::dev::join_abort_drill::OnBoot();
    coop::dev::chat_drill::OnBoot();
    coop::dev::show_census::OnBoot();
    coop::dev::rows_drill::OnBoot();
    coop::dev::show_drill::OnBoot();
    coop::dev::nameplate_probe::OnBoot();
    coop::dev::ragdoll_body_drill::OnBoot();
    coop::dev::skin_load_drill::OnBoot();
    coop::dev::guest_sets_drill::OnBoot();
    coop::dev::object_index_probe::OnBoot();  // [dev] the red of the index's share inside a load
    coop::dev::class_index_parity::OnBoot();  // [dev] the index's answers to the class finders against the walk
    coop::dev::tick_probe::OnBoot();  // [dev] the world tick's detour goes in here when the row is on

    // The Join entry point: the native button injected above NEW GAME in VOTV's main menu,
    // Join opens the server browser; hosting is the bar on the game's Start game screen. ui_menu_C resolves lazily with a
    // bounded retry. [coop] multiplayer_menu_off=1 hides the Join a game line alone.
    coop::multiplayer_menu::Init();
    // The native surfaces' own release watches, queued for the game thread (the brush selftest runs when the menu is up).
    ui::native_surface::Init();
    ui::end_reason_dialog::Init();
    ui::bug_report_window::Install();   // follows the report's status from before the first one
    ui::game_build_dialog::Init();
    ui::settings_check_dialog::Init();   // after the game build popup, which the kit then shows first
    ui::data_place_dialogs::Init();    // what the start of the player's folders has to tell him, at the main menu
    ui::content_offer_dialog::Init();

    // The Players page of the pause menu: its two pause-menu watches, its session-end surface and its observers. Once, before
    // any session can exist.
    ui::pause_players::Install();
    ui::skins_screen::Install();   // after the Players page, whose watches its pause-menu edges come from
    ui::host_tools::window::Install();   // the Tools window: its watches, before any session
    coop::dev::host_tools_drill::Install();   // [dev] host_tools_drill: listens for the role lines
    coop::dev::object_labels_drill::Install();   // [dev] object_labels_drill: listens for the hosting line
    coop::dev::mute_drill::Install();   // [dev] mute_drill: its rows, and the second life's choice to hide its plate
    coop::dev::radio_rule_drill::Install();   // [dev] radio_rule_drill: its row, and the marker door
    // A client the server denies hiding its plate is told: its rights arrive at the menu, before its world.
    coop::plate_right::Install(&session_runtime::Session());
    // A guest is told what the host lets it do; its bits arrive at the menu too.
    coop::permissions::rights_told::Install(&session_runtime::Session());
    // Whether cheats are on: before any session, and with none, as a lone player's game asks it too.
    coop::cheats::world_cheats::Install(&ui::mod_keys::CheatMenuKeyName);

    // Test only (VOTVCOOP_MENU_PROCEED=1): auto-advance past the content-warning screen so an
    // autonomous run reaches the main menu. Never on by default.
    coop::dev::menu_proceed::Init();

    // The VOTVCOOP_SPAWN_TRIGGER file watcher, the autonomous NPC-spawn path (host install and
    // broadcast, client mirror); hands-on spawning is the Tools window's Creatures tab. A no-op without the env.
    coop::dev::spawn_npc::Init();

    // Test only (VOTVCOOP_TEST_SAVE_ENUM=1): the native save browser (VOTV's loadSlots) verified at
    // the menu.
    coop::dev::save_probe::Init();

    // The native-UI probe (ini native_ui_probe=1): the read-only UMG resolve census, the donor
    // residency, the menu switcher's child map, and the count of frames presented while no world
    // exists; native_ui_probe_write=1 adds the one write. It rides the menu tick observer, since at
    // boot there is no menu and a null donor is indistinguishable from an absence.
    coop::dev::native_ui_probe::Init();

    // The session the close handler stops, handed over before any window message can arrive; the
    // window itself is found and subclassed by coop/input/game_window_proc from the frame tail.
    coop::shutdown::SetSession(&session_runtime::Session());
    // The game window's one subclass, from boot: the window usually exists by now, and a close or a
    // native text field must not wait for the play loop's first frame (about 1.5 s into the
    // menu scenario). If it is not there yet, the frame tail's Tick finds it. Called once here,
    // before the timeline thread that drives the pump exists, so Tick's state has one writer at a time.
    coop::input::game_window_proc::Tick();
    coop::dev::join_minimized_drill::OnBoot();  // [dev] the window it minimizes is known here

    auto* scenario = new std::string(cfg::ReadScenario());
    if (HANDLE t = ::CreateThread(nullptr, 0, TimelineThread, scenario, 0, nullptr)) {
        ::CloseHandle(t);
    } else {
        delete scenario;
        UE_LOGE("harness: failed to start timeline thread");
    }
}

}  // namespace harness
