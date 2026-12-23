// harness/session_runtime.cpp -- the coop session's lifecycle driver on the TimelineThread: it
// owns g_session, brings a session up, and runs the one play loop for the env-configured and the
// menu paths (harness/session_runtime.h states the boundary).

#include "harness/session_runtime.h"

#include "harness/compat_boot.h"
#include "harness/fingerprint_census.h"
#include "harness/host_slot_gate.h"
#include "harness/sdk_check.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/walk_timer.h"
#include "harness/join_leave.h"
#include "harness/pump.h"
#include "harness/session_selftests.h"
#include "harness/world_boot.h"

#include "coop/config/config.h"
#include "coop/creatures/npc_sync.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/hotbar_icon_probe.h"
#include "coop/dev/load_reroll_watch.h"
#include "coop/dev/join_abort_drill.h"
#include "coop/dev/rehost_rejoin.h"
#include "coop/dev/solo_tilde_drill.h"
#include "coop/dev/world_cheats_drill.h"
#include "coop/input/clipboard.h"
#include "coop/dev/restore_vitals.h"
#include "coop/dispatch/event_feed.h"
#include "coop/items/hotbar_icon_edge.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/moderation/ban_list.h"
#include "coop/moderation/mute_list.h"
#include "coop/moderation/moderation.h"
#include "coop/moderation/seen_players.h"
#include "coop/net/announce_facts.h"  // the lobby's facts: wired to the heartbeat, begun with a host session
#include "coop/net/session.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/movement_ledger.h"
#include "coop/player/player_profile_store.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster.h"
#include "coop/props/prop_lifecycle.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/trash_morph_gate.h"
#include "coop/save/save_guard.h"
#include "coop/save/save_transfer.h"
#include "coop/session/join_beacon.h"
#include "coop/session/host_start.h"
#include "coop/session/join_curtain_state.h"  // the cover kept over the way out
#include "coop/session/host_state.h"
#include "coop/session/join_progress.h"
#include "coop/session/local_grants.h"
#include "coop/session/net_pump.h"
#include "coop/session/server_settings_sync.h"
#include "coop/text/utf8_codec.h"
#include "coop/session/session_hooks.h"
#include "coop/session/session_manager.h"
#include "coop/session/shutdown.h"
#include "coop/server_profile/server_profile.h"
#include "coop/session/subsystems.h"
#include "coop/session/teleport_client.h"
#include "coop/props/food_tick_gate.h"
#include "coop/world/plant_gate.h"
#include "coop/props/fireext_thrust_sync.h"
#include "coop/interactables/woodchipper_gate.h"
#include "coop/world/spawn_authority.h"
#include "coop/net/end_reason.h"  // the named reason a join that reached the world load ends on
#include "ui/host_tools/spawn_menu_tools.h"
#include "ui/server_browser_surface.h"  // the browser's one door
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <windows.h>
#define PSAPI_VERSION 2      // K32GetProcessMemoryInfo from kernel32 -- no psapi.lib link
#include <psapi.h>           // GetProcessMemoryInfo (the 30 s mem heartbeat)

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace harness::session_runtime {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;

// The single networking session; off until a scenario or a menu action starts it.
coop::net::Session g_session;

void Post(GT::Task t) { GT::Post(std::move(t)); }

// A host start is made for one world (`generation`, 0 = none), and its announce and its wait take seconds:
// a player who quit or loaded elsewhere meanwhile must not have a session started in the world they went to.
bool HostWorldGone(uint32_t generation) {
    return generation != 0 && (ue_wrap::world_identity::Generation() != generation ||
                               ue_wrap::world_identity::CurrentWorldKind() != ue_wrap::world_identity::WorldKind::Gameplay);
}

// Its lobby ends, and the player is told.
void DropStaleHostStart(uint32_t generation) {
    UE_LOGI("harness: discarding stale host start -- the world it was made for is gone (gen %u, now %u)", generation,
            ue_wrap::world_identity::Generation());
    coop::host_state::EndHostedLobby();
    coop::host_notice::SayCancelled();
}

}  // namespace

// Spawn the second player the moment the local mainPlayer_C exists: a ~100 ms poll on the game
// thread (engine state is read only there). The flag is a shared_ptr so it outlives the loop if
// a posted check is still queued.
void SpawnSecondPlayerWhenReady() {
    UE_LOGI("play: waiting for STORY gameplay, spawn 2nd player the instant it's ready");
    for (int i = 0; i < 1200; ++i) {  // ~120 s safety cap
        if (coop::shutdown::IsShuttingDown()) {
            UE_LOGI("play: SpawnSecondPlayerWhenReady aborting -- shutdown signaled");
            return;
        }
        auto state = std::make_shared<std::atomic<int>>(0);  // 0 pending,1 not-ready,2 ok,3 failed
        Post([state, i] {
            if (coop::puppet_drive::Puppet(1).valid()) { state->store(2); return; }
            void* local = coop::players::Registry::Get().Local();
            const bool diag = (i % 20 == 0);  // ~every 2 s
            if (!local) {
                if (diag) {
                    void* w = R::FindObjectByClass(P::name::WorldClass);
                    UE_LOGI("play[wait %d]: no mainPlayer_C; world=%ls objs=%d", i,
                            w ? R::ToString(R::NameOf(w)).c_str() : L"(none)", R::NumObjects());
                }
                state->store(1); return;
            }
            // A mainPlayer_C also exists at the menu and in the preLoad world; a puppet spawned against it
            // lands in a world the level load then destroys. The world's own game mode says which world
            // this is (world_identity): wait for a positive Gameplay.
            if (ue_wrap::world_identity::CurrentWorldKind() != ue_wrap::world_identity::WorldKind::Gameplay) {
                if (diag) UE_LOGI("play[wait %d]: the current world is not (yet) a gameplay world -- waiting", i);
                state->store(1);
                return;
            }
            ue_wrap::FVector p{};
            ue_wrap::engine::TryGetActorLocation(local, p);   // for the line below only
            UE_LOGI("play: mainPlayer_C ready @ (%.0f,%.0f,%.0f) -- spawning puppet", p.X, p.Y, p.Z);
            state->store(coop::puppet_drive::Puppet(1).Spawn() ? 2 : 3);
        });
        // Shutdown-aware like its two siblings: a posted task the game thread never drains holds
        // this thread for as long as that lasts.
        while (state->load() == 0 && !coop::shutdown::IsShuttingDown()) ::Sleep(5);
        const int s = state->load();
        if (s == 2) {
            UE_LOGI("play: 2nd player spawned the moment the local player was ready");
            return;
        }
        if (s == 3) UE_LOGW("play: spawn attempt failed; retrying");
        // No sandbox fallback: coop targets story mode through the save system.
        ::Sleep(100);  // local player not in world yet -> poll again
    }
    UE_LOGW("play: gave up waiting for local mainPlayer_C");
}

// Bring up a session on g_session: reset the per-session edge state, wire every subsystem,
// (host) back the save up and load the ban list on every topology, then Start. The one path for
// "start a coop session", from the env boot and from a browser action; on the TimelineThread,
// since Start spawns the net thread and the save backup is a blocking copy. Returns Start()'s
// success, which the browser-join path uses to Fail the join when no connect edge will arrive.
bool StartCoopSession(const coop::net::Config& netCfg, coop::net::Refusal* why, uint32_t worldGeneration) {
    // Never start once teardown has begun: the net thread would be spawned after the single Stop()
    // and joined at static destruction, the loader-lock hazard the project forbids.
    if (coop::shutdown::IsShuttingDown()) {
        UE_LOGW("harness: StartCoopSession ignored -- shutdown in progress");
        return false;
    }
    // Refused before anything is wired, under a code the player can read, as Session::Start refuses
    // what the ICE policy refuses: the backstop for a door that starts a session directly (the env and
    // dev boots); every join and host action has refused already (coop/session/host_state.h).
    if (const coop::net::Refusal r = coop::host_state::SubstrateRefusal();
        r.code != coop::net::EndReason::None) {
        UE_LOGW("harness: refusing to start a session -- [%s] %s (%s)", coop::net::Describe(r.code).id,
                coop::net::Describe(r.code).text, r.detail.c_str());
        if (why) *why = r;
        return false;
    }
    // A host waits for the players' files to have moved and holds its save before anything reads or backs them up.
    if (netCfg.role == coop::net::Role::Host && !g_session.running() && !harness::host_slot_gate::Admit(why))
        return false;
    // Asked again after that wait: the world the start was made for may be gone by now.
    if (HostWorldGone(worldGeneration)) {
        harness::host_slot_gate::Release();
        if (why) *why = {coop::net::EndReason::None, {}};
        return false;
    }
    // The nickname's source of truth is session_manager (config at boot, the browser after).
    {
        // session_manager holds UTF-8 (the ini and the browser's input both emit it); a per-byte
        // widen here turned every non-ASCII name into mojibake before the sanitiser saw it.
        const std::string n = coop::session_manager::Nickname();
        coop::event_feed::SetLocalNickname(coop::text::FromUtf8Lossy(n.data(), n.size()));
    }
    coop::event_feed::OnSessionStart();
    // Rows are per session (a stale anchor across a restart would read as a teleport); the call
    // also runs the ledger's un-gated arithmetic self-test.
    coop::movement_ledger::OnSessionStart();
    // The un-gated selftests of the modules no LAN drill stages (harness/session_selftests.h).
    harness::session_selftests::RunAll();
    // Reset net_pump's edge detectors, so a Stop/Start on one process carries no stale "was
    // connected" or "was holding" entries into the new session.
    coop::net_pump::OnSessionStart();
    // The hosted server's folder (coop/server_profile), known before the session layer is filled:
    // the stores a server owns are written under it.
    // The folder it returns goes to the stores a server owns, which keep it for their writes.
    const std::wstring serverDir = (netCfg.role == coop::net::Role::Host)
        ? coop::server_profile::EnsureHosted(coop::session_manager::Nickname())
        : std::wstring{};
    // The config's session layer begins with the session, before the transport can deliver a row.
    coop::server_settings_sync::OnSessionStart(netCfg.role == coop::net::Role::Host);
    coop::prop_lifecycle::SetSession(&g_session);
    coop::npc_sync::SetSession(&g_session);
    coop::prop_snapshot::SetSession(&g_session);
    coop::join_beacon::SetSession(&g_session);
    coop::dev::restore_vitals::SetSession(&g_session);
    coop::teleport_client::SetSession(&g_session);
    // The two dev answers: dev_gate is AUTHORITY (the host alone writes the shared world),
    // local_grants the host's grant of each local dev feature to this machine.
    coop::dev_gate::SetSession(&g_session);
    coop::session::local_grants::Install(&g_session);
    coop::moderation::SetSession(&g_session);
    // The per-player inventory subsystem installs pre-world, here, not through the world-gated
    // subsystems::Install: its receiver buffers the host's pushed blob during the menu-mode
    // transfer wait, and the SaveObjectReadyHook must be armed before BootStorySaveBlocking so it
    // fires on the join's own load. Idempotent across Stop/Start.
    coop::player_inventory_sync::Install(&g_session);
    // The spawner refusals are keyed pre-world as well (coop/world/spawn_authority.h): a joining
    // client's spawners tick from its world's first frame, and nothing orders that after the pawn
    // subsystems::Install waits for. Idempotent across Stop/Start.
    coop::spawn_authority::Install(&g_session);
    // A joining client's world foods tick from its world's first frame as well: the tick rows are keyed here, by
    // class and name, after the session spawn_authority reads. Idempotent across Stop/Start.
    coop::food_tick_gate::Install();
    // A client's plants are refused the same way, on the session spawn_authority holds: they tick from the world's first frame.
    coop::plant_gate::Install();
    coop::fireext_thrust_sync::Install(&g_session);
    // And a client's woodchippers: their tick and intake are refused from the world's first frame, and a player's pour
    // and press at one is asked of the host (the session it sends on is this one).
    coop::woodchipper_gate::Install(&g_session);
    // And the trash morph gate's three verbs: a joiner's pile loads with the save, and the watch is
    // by class and name, so no pile runs a morph unjudged. Idempotent across Stop/Start.
    coop::trash_morph_gate::Install(&g_session);
    if (netCfg.role == coop::net::Role::Host) {
        // The lobby's facts begin empty and read: before the session can seat anyone, so the ledger's first
        // transition (the host's own row) is taken.
        coop::net::announce_facts::BeginHosting();
        // Snapshot the canonical save before coop injects state (host only; clients are
        // save-blocked); synchronous, so it completes before Start.
        coop::save_guard::BackupSaveOnSessionStart();
        // The players' profile folder of an older build, said once: the store reaches a path only
        // at a new-game forget, a world save or a join.
        coop::player_profile_store::NoteLegacyFolder();
        // The seen-players registry, host bookkeeping on any topology (on a relayed or unknown
        // path a record keeps the address it last had, and none if it never had one).
        coop::seen_players::Load();
        // The ban list, on every topology: read from the hosted server's folder, and asked at the
        // identity proof, which both transports pass.
        coop::ban_list::Load(serverDir);
        // The mute list, from the same folder: asked at every chat line and voice frame.
        coop::mute_list::Load(serverDir);
        // The server's permission store, read here and published to the game thread before
        // Start spawns the net thread, so every check a client's line causes sees it.
        coop::permissions::host::OnHostStart(
            serverDir, coop::server_profile::IdForHosting(coop::session_manager::Nickname()).id);
    }
    // The client's connecting state is not raised here but by the browser connect actions, so the
    // join state is browser-join only; the env and autotest client boot reaches this function
    // directly and shows nothing.
    // A player who joins a game starts it with the spawn menu's switch off.
    if (netCfg.role == coop::net::Role::Client) ui::host_tools::spawn_menu_tools::OnJoinStart();
    const bool ok = g_session.Start(netCfg, coop::session_hooks::Game(netCfg.role), why);
    // The host's session listens: the master checks its row from the beat this asks for.
    if (ok && netCfg.role == coop::net::Role::Host) coop::net::announce_facts::SetLobbyStarted(true);
    // A session that never ran never stops, so the stop listener will not end its layer; a Start
    // refused because a session already runs must not end that one's.
    if (!ok && !g_session.running()) coop::server_settings_sync::OnSessionEnd();
    UE_LOGI("harness: ==== COOP SESSION START (%s / %s)%s ====",
            netCfg.role == coop::net::Role::Host ? "host" : "client",
            netCfg.topology == coop::net::Topology::P2P ? "p2p" : "lan-direct",
            ok ? "" : " -- START FAILED");
    // The host starts in a loaded level whose world may still be starting up: `rig: READY hosting` is
    // said by host_world_settle once that world has settled, and a join waits for the same edge.
    return ok;
}

// The main loop on the TimelineThread. Each tick: with no session running, poll host_state
// for a browser-initiated start and boot it here (Start and the save backup must not run on the
// game thread); post the per-tick pump; ~2 s stats while running. One loop for the env "play"
// path and the native menu path.
namespace {

// The lobby's live player count for the heartbeat, on the announcer's worker thread, so atomics
// only: running() and connectedPeerCount() (the peerConns_ and ready arrays); g_session is
// process-lifetime. Not role(), a plain field, and only a host announces. +1 is the host itself;
// before the session starts (the lobby is announced first) 1 is the honest
// answer. A joiner is undercounted for its admission round trip (the pending band holds no seat),
// invisible at a 30 s cadence.
int LobbyPlayerCount() {
    if (!g_session.running()) return 1;
    return g_session.connectedPeerCount() + 1;
}

// The host's players counted by the link it measures on each (the host's own slot is none), for the lobby
// heartbeat beside the count; a read of each connection's status, which the transport allows off its thread.
coop::net::lobby::LobbyLinks LobbyLinkCounts() {
    coop::net::lobby::LobbyLinks l;
    if (!g_session.running()) return l;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        switch (g_session.LinkKindForSlot(slot)) {
            case coop::net::LinkKind::Relayed: ++l.relayed; break;
            case coop::net::LinkKind::Direct:  ++l.direct; break;
            case coop::net::LinkKind::Lan:     ++l.lan; break;
            default: break;
        }
    }
    return l;
}

// Is a gameplay world up RIGHT NOW? Asked of the module that owns world identity rather than of a
// boot parameter, because the two are not the same question and a launch that reaches gameplay
// later answers them differently. Free to ask: the memo behind it refreshes at 10 Hz on the game
// thread and every other call is an atomic load. Unknown is not Gameplay on purpose -- a gate that
// STARTS something wants a positive answer, and the kind is Unknown across every travel.
//
// DEGRADED fails OPEN, the direction world_identity's header prescribes: a recook that renames one
// of the three properties the chain needs leaves the kind Unknown for the life of the process, and
// reading that as "no world" would take the observers below off every path again -- this split's
// own defect, reintroduced by its instrument. Nothing here fears a false positive: the branch is
// reached only with no session, and everything it starts re-asks for itself.
bool InGameplayWorld() {
    if (ue_wrap::world_identity::Degraded()) return true;
    return ue_wrap::world_identity::CurrentWorldKind() ==
           ue_wrap::world_identity::WorldKind::Gameplay;
}

// The compatibility checks -- sdk_check's names and the fingerprint census's bytecode -- run once a process, in its
// first gameplay world, whatever route led there: a launcher scenario, or a player's own launch that loads or joins
// from the menu. They are the player's check: started only by the test scenarios, a player never had them. A
// degraded world identity reads as a gameplay world (above), which on a changed build is the launch to check.
// Game thread; posted, so a fault in either cannot take the composite with it.
void StartCompatChecksOnce() {
    static bool s_started = false;
    if (s_started) return;
    // The checks find classes through the object index, which applies a world load's events over several
    // drains (145,922 queued at one load, measured): until it has caught up a loaded class reads as missing.
    if (ue_wrap::object_index::Backlog() != 0) return;
    s_started = true;
    Post([] {
        ue_wrap::ScopedWalkTimer walk("compat checks start");
        harness::fingerprint_census::Run();  // its pending line becomes its progress; the boot marked both pending
        harness::sdk_check::Run();
    });
}

// A menu-mode join whose session refused to start leaves the player where its sentence tells them
// to act: the notice for the dialog, the cover dropped (which drains the abort as well), the save
// transfer armed for this join disarmed, since no session will ever disconnect to do it, and the
// browser back. The shape is world_boot's failed-world exit, less the session stop.
void FailRefusedMenuJoin_(const coop::net::Refusal& why) {
    coop::join_progress::Fail(why.code, why.detail);
    coop::join_progress::Reset();
    coop::save_transfer::OnDisconnect();
    // Opening the browser starts its HTTP workers, which a teardown must not.
    if (!coop::shutdown::IsShuttingDown()) ui::server_browser_surface::Open();
    ue_wrap::log::Flush();
}

// A client join whose world could not be left: the notice for the dialog and the cover dropped, as a refused start
// leaves it, and the browser back only at the menu -- never over the world the player still stands in.
void FailLeaveForJoin_() {
    coop::join_progress::Fail(coop::net::EndReason::WorldNotLeft, "the join from this world cannot start");
    coop::join_progress::Reset();
    if (!coop::shutdown::IsShuttingDown() &&
        ue_wrap::world_identity::CurrentWorldKind() == ue_wrap::world_identity::WorldKind::Other)
        ui::server_browser_surface::Open();
    ue_wrap::log::Flush();
}

// The menu-mode client join, from the menu: the transfer armed, the session started, the host's world loaded. A
// synchronous Start failure means no connect edge will ever clear the cover, so its refusal is settled here.
// Blocks the TimelineThread through the load, the abort drained inside.
void StartMenuModeJoin_(const coop::net::Config& cfg) {
    UE_LOGI("harness: menu-mode client join -- save-transfer bootstrap");
    coop::save_transfer::ClientArm();
    coop::net::Refusal why{coop::net::EndReason::CouldNotStart, {}};
    if (!StartCoopSession(cfg, &why))
        FailRefusedMenuJoin_(why);
    else
        harness::world_boot::DriveMenuModeJoinWorldBoot();
}

}  // namespace

void InstallLobbyHeartbeatSources() {
    coop::session_manager::SetPlayerCountSource(&LobbyPlayerCount);
    coop::session_manager::SetLinksSource(&LobbyLinkCounts);
    coop::session_manager::SetFactsSource(&coop::net::announce_facts::Copy, &coop::net::announce_facts::RequestRead);
    coop::net::announce_facts::SetBeatRequester(&coop::session_manager::RequestLobbyBeat);
}

void CoverTheWayOut() {
    if (coop::dev::join_abort_drill::SkipsCoverOnWayOut()) return;  // [dev] the drill's red
    // Only where a travel to the menu will follow: a client session to end, or a leave already travelling. A
    // stale abort over a host's world must leave no cover, since no menu edge would take it down.
    if ((g_session.running() && g_session.role() == coop::net::Role::Client) || harness::join_leave::GoingToMenu())
        coop::join_curtain_state::Leave();
}

bool EndClientSession(const char* why) {
    // The client-role guard the three timeline stop sites carried, in one place: a stale cancel must
    // never Stop a host session that has since started (a self-join Cancel once killed the host the
    // instant it started). A host, or an already-stopped session, is left alone: only a flee stops a
    // client session elsewhere, and it travels to the menu itself.
    if (!(g_session.running() && g_session.role() == coop::net::Role::Client)) return false;
    // Stop on this (the timeline) thread, where the net-thread join belongs, then tear the coop state
    // down on the game thread and wait for it: the next start begins on nothing this session left, and
    // no destroy seam runs against a half-ended session. MTA has a synchronous CModManager::Unload (its
    // connect/reconnect in CCommandFuncs.cpp, quit in CCore.cpp:1597, and CConnectManager.cpp:79 all use
    // it); our divergence is that EVERY end waits here synchronously, where MTA's disconnect and kick
    // paths defer through RequestUnload. Stop releases its lifecycle mutex before this RunAndWait, so the
    // game thread never blocks on a timeline thread that is itself waiting on the game thread.
    g_session.Stop();
    // Process shutdown is the one exemption, and a divergence from MTA (whose quit runs Unload at
    // CCore.cpp:1597 before TerminateProcess at :1602): our DoShutdown has already uninstalled the game-thread
    // pump, so a RunAndWait would never drain -- stop only, no teardown, the process exiting regardless. Nor a
    // return or the browser, whose opening starts HTTP workers a teardown must not.
    if (coop::shutdown::IsShuttingDown()) return true;
    // The teardown's own game-thread task also reads where the player stands, before it tears down, so a fault
    // cannot lose the read: the world kind, which refreshes there and so is fresh even when the task waited
    // behind a level load, and whether a flee of this session is under way -- one posted from a tick before
    // the stop, and run first, travels to the menu itself, and a second travel would load the menu twice.
    namespace WI = ue_wrap::world_identity;
    WI::WorldKind kind = WI::WorldKind::Unknown;
    bool fleeing = false;
    const int r = GT::RunAndWait([why, &kind, &fleeing](std::atomic<int>& done) {
        kind = WI::CurrentWorldKind();
        fleeing = coop::net_pump::IsFleeing();
        coop::net_pump::TearDownSession(g_session, why);
        done.store(1, std::memory_order_release);
    });
    if (r == GT::kTaskFaulted)
        UE_LOGE("harness: session teardown FAULTED during a client stop (%s) -- coop state left "
                "half-cleared; the faulting module's dump names it", why);
    if (coop::shutdown::IsShuttingDown()) return true;  // began during the teardown's wait
    if (fleeing) return true;                            // the flee's travel takes the player to the menu
    // The player ends at the menu, as MTA forces its main menu back after every unload
    // (reference/mtasa-blue/Client/core/CModManager.cpp:286-289) and as a session that a flee ended is taken there:
    // a world that is not the menu -- the host's, which the join loaded -- is left through join_leave's travel; at
    // the menu the browser opens, now or once the menu stands. The browser is ours: MTA shows its menu only, while
    // a menu join here starts at the browser, so the player is put back where it began. Two owners travel where MTA
    // has one funnel (TryStop, CModManager.cpp:237-289, reached by Unload's immediate stop, :119-126, and by
    // RequestUnload's deferred one through DoPulsePostFrame, :33-47 and :79-111): our menu is a level, so the end
    // is an asynchronous travel, which a flee makes from the session's tick on the game thread, and a timeline stop
    // site, with no tick to make it from, through join_leave's retried ask. A degraded world reader cannot tell a
    // world from the menu, so it moves nobody and the browser opens as at the menu (join_leave says so once).
    if (!harness::join_leave::BeginReturn(kind)) {
        coop::join_curtain_state::EndLeaving();   // no travel: nothing to cover
        ui::server_browser_surface::Open();
    }
    return true;
}

void RunPlayLoop(bool bootedIntoGameplay) {
    int tick = 0;
    bool wasRunning = false;     // the session's running-to-stopped edge
    bool wasHostSession = false;  // and whether the session that was running was the host's
    while (!coop::shutdown::IsShuttingDown()) {
        // A client join abort (Cancel, or a connect failure): end the session here (the thread Stop's
        // join belongs on), drop the loading state, and put the player at the menu with the browser;
        // multiplayer_menu restores the hidden menu once join_progress goes inactive. One drain for both
        // paths.
        if (coop::join_progress::TakeAbortRequest()) {
            CoverTheWayOut();              // before the Reset, which would drop the cover over a world being left
            coop::join_progress::Reset();  // the join state first, as in the transfer loop's drain
            // Only a client join is abortable here; EndClientSession's role guard ignores a stale
            // cancel that would otherwise Stop a host session that has since started (a self-join
            // Cancel once killed the host the instant it started), ends the client session's coop
            // state -- the aborted-join inventory among it -- before this returns, and starts the
            // player's way to the menu.
            if (EndClientSession("join aborted -- client cancelled")) {
                UE_LOGI("harness: join aborted -- the client session ended");
            } else if (harness::join_leave::Active()) {
                // A join cancelled while this world is left for the menu: the join state goes. A join's
                // leave ends at its next step (reopening the browser once the travel had dispatched);
                // a return goes on to the menu, where the browser opens. A travel under way stays covered.
                UE_LOGI("harness: join cancelled while this world is left for the menu -- clearing the join state");
            } else {
                // A host running, or nothing: a stale client abort; the join state is cleared only, never
                // a Stop of the host or the browser over gameplay.
                UE_LOGI("harness: stale join-abort with no client session -- clearing the join state only");
            }
            // A failed or cancelled join is a milestone a bug report must capture: flush the log
            // now rather than leave it in the buffered stream.
            ue_wrap::log::Flush();
        }
        if (!g_session.running() && !coop::shutdown::IsShuttingDown()) {
            // No start begins over an owed end: a session stopped without its game-thread teardown yet
            // -- a flee whose teardown is in flight on the game thread while this timeline thread
            // already sees the session stopped -- is finished here before any start below, as MTA's
            // Start unloads a mod still loaded (CModManager.cpp:134-135). One atomic compare per idle
            // pass; the RunAndWait runs only when an end is owed, and is a no-op by the count if the
            // flee's own teardown already ran.
            if (coop::net_pump::EndOwed(g_session)) {
                const int r = GT::RunAndWait([](std::atomic<int>& done) {
                    coop::net_pump::TearDownSession(g_session, "owed end before a new start");
                    done.store(1, std::memory_order_release);
                });
                if (r == GT::kTaskFaulted)
                    UE_LOGE("harness: the owed-end teardown FAULTED before a new start -- coop state "
                            "left half-cleared; the faulting module's dump names it");
            }
            // Browser Join / Direct connect: start immediately on the current world, or, for a client join
            // that starts inside a world, once join_leave has left it for the menu. A return to the menu
            // after a client session's end is stepped here too, and a start waits for it.
            if (!g_session.running()) {
                coop::net::Config left;
                const harness::join_leave::Outcome leave = harness::join_leave::Step(left);
                if (leave == harness::join_leave::Outcome::AtMenu) {
                    StartMenuModeJoin_(left);
                } else if (leave == harness::join_leave::Outcome::Failed) {
                    FailLeaveForJoin_();
                } else if (leave == harness::join_leave::Outcome::CancelledLeft &&
                           !coop::shutdown::IsShuttingDown()) {
                    ui::server_browser_surface::Open();  // at the menu, as a cancelled menu join leaves it
                } else if (leave == harness::join_leave::Outcome::ReturnFailed &&
                           !coop::shutdown::IsShuttingDown()) {
                    // The player is still in the world, where no browser opens: the notice tells them, with
                    // no join or cover behind it (an earlier notice of the same join stands instead).
                    coop::join_progress::NoteDisconnect(
                        coop::net::EndReason::WorldNotLeft,
                        "the session has ended; restart the game if its pause menu cannot leave either",
                        /*afterJoin=*/false);
                }
                // The covered way out (join_curtain_state::Leaving) ends at the menu world's edge, which ui/join_cover
                // hears. Here it ends where no such edge is coming or it has passed: a failed leave or return leaves
                // the player in this world, under no cover, and a return that arrived is at the menu. CancelledLeft
                // travelled and waits for the edge; Cancelled, AtMenu, Waiting and Idle set no Leaving of their own.
                if (leave == harness::join_leave::Outcome::Failed || leave == harness::join_leave::Outcome::ReturnFailed ||
                    leave == harness::join_leave::Outcome::Returned)
                    coop::join_curtain_state::EndLeaving();
                // Asked afresh, not read from `leave`: a join started above can end inside this pass and
                // begin a return, and a pending start must not reach join_leave::Begin over it.
                bool started = false;
                coop::net::Config pending;
                uint32_t pendingGeneration = 0;
                if (!harness::join_leave::Active() && !g_session.running() &&
                    coop::host_state::TakePendingStart(pending, &pendingGeneration)) {
                    // The stale-start guard: a browser client join raises join_progress at the
                    // click, and the master round trip can QueueStart after the player cancelled; a
                    // start whose join is no longer Active is discarded rather than ghost-started.
                    if (pending.role == coop::net::Role::Client && !coop::join_progress::Active()) {
                        UE_LOGI("harness: discarding stale browser client start -- join no longer active (cancelled/failed)");
                    } else if (pending.role == coop::net::Role::Host && HostWorldGone(pendingGeneration)) {
                        DropStaleHostStart(pendingGeneration);
                    } else {
                        started = true;
                        // A queued host start is the browser's host or the env host after its announce answered.
                        UE_LOGI(pending.role == coop::net::Role::Client ? "harness: browser-initiated coop session"
                                                                        : "harness: queued host session start");
                        coop::net::Refusal why{coop::net::EndReason::CouldNotStart, {}};
                        // The menu-mode client join: connect at the menu, download the host's save,
                        // load that world, then net_pump announces world-ready and the host
                        // replays; the player never sees a divergent fresh world. ONE fallback
                        // survives, a host that genuinely has no save, which is an answer and not
                        // a timeout; a failed transfer or a world that will not load ends the join
                        // by name. Blocks the TimelineThread, the abort drained inside.
                        //
                        // BOTH halves below are required. The direct arm is for a process that
                        // auto-loaded its OWN world at boot -- only the play test scenario boots so,
                        // as a host or solo run; an env client boots at the menu -- AND still stands
                        // in it: the boot fact alone would send one that quit to the menu, or whose
                        // host session ended and fled there, into a connect with no world to connect
                        // in. A client in any other world downloads the host's -- that world is not
                        // the join's -- and leaves its own for the menu first, since the menu join
                        // assumes the menu (join_leave).
                        if (pending.role == coop::net::Role::Client &&
                            !(bootedIntoGameplay && InGameplayWorld())) {
                            if (!harness::join_leave::Begin(pending)) StartMenuModeJoin_(pending);
                        } else if (!StartCoopSession(pending, &why,
                                                     pending.role == coop::net::Role::Host ? pendingGeneration : 0)) {
                            if (why.code == coop::net::EndReason::None) {
                                DropStaleHostStart(pendingGeneration);
                            } else if (pending.role == coop::net::Role::Host) {
                                // The start was refused or failed (this build's substrate, the ICE policy, a port Windows will
                                // not open): the player is told why, the lobby it announced is withdrawn so no phantom listing
                                // stays, and the world stays single player. A port another program holds does NOT fail the
                                // listen: the dual-stack bind succeeds beside an IPv4 socket, which then gets the IPv4
                                // datagrams (measured with that bind order), so host_start asks Windows before the start.
                                coop::host_notice::SayCouldNotStart(why);
                                coop::host_state::EndHostedLobby();
                            } else {
                                // A client standing in its own booted world gets the notice,
                                // and the abort drain clears the cover: never a browser over
                                // gameplay.
                                coop::join_progress::Fail(why.code, why.detail);
                            }
                        } else if (pending.role == coop::net::Role::Host && pending.topology == coop::net::Topology::LanDirect) {
                            coop::host_start::SayOpenPort(pending.port);   // the listen stands
                        }
                    }
                }
                // A return that reached the menu: the browser, unless a start began in this pass or a join
                // is under way, which owns the screen (its own end opens the browser if it fails).
                if (leave == harness::join_leave::Outcome::Returned && !started &&
                    !coop::join_progress::Active() && !coop::shutdown::IsShuttingDown())
                    ui::server_browser_surface::Open();
            }
        }
        const bool running = g_session.running();
        // The hosted save is held for as long as its session runs, and let go by the thread that took it.
        if (!running) harness::host_slot_gate::Release();
        // A host session ends only through a flee (a local death the revive gave up on, or a quit),
        // which stops it, tears the coop state down and travels to the menu on its own. What remains is
        // the lobby: its lifetime is the host session's, so delist it now or the heartbeat keeps a dead
        // lobby listed forever (a host killed in the world stayed in the browser). Blocking HTTP is fine
        // on the TimelineThread.
        if (wasRunning && wasHostSession && !running && !coop::shutdown::IsShuttingDown()) {
            UE_LOGI("harness: host session ended -- delisting the lobby");
            coop::host_state::EndHostedLobby();
        }
        wasRunning = running;
        if (running) wasHostSession = (g_session.role() == coop::net::Role::Host);
        // The leave's state is this thread's; the composite gets it by value.
        const bool leaving = harness::join_leave::Active();
        harness::pump::PostComposite([running, bootedIntoGameplay, leaving] {
            // One live answer per tick, on the game thread, which is where the world memo
            // refreshes; every consumer below that names a STATE reads this rather than the boot
            // parameter.
            const bool inGameplayWorld = InGameplayWorld();
            harness::compat_boot::RefreshIfScansMoved();  // a scan decided since the boot's report
            if (inGameplayWorld) StartCompatChecksOnce();
            // [dev] The solo tilde drill, in a world with or without a session; a latched flag read when off.
            coop::dev::solo_tilde_drill::Tick(running ? &g_session : nullptr);
            coop::dev::world_cheats_drill::Tick(running ? &g_session : nullptr);  // [dev] the cheats switch drill, alone too
            if (running) {
                coop::net_pump::Tick(g_session);
            } else {
                // The script-gate hold ends with the session's teardown -- TearDownSession ->
                // DisconnectAll releases it, whatever stopped the session -- so this branch leaves it
                // alone. A faulted teardown that left it held is the faulting module's to name, not this
                // tick's to paper over half-cleared state.
                if (bootedIntoGameplay) {
                    // A run that auto-loaded its own world and may yet be joined: keep the coop
                    // observers armed so a session starting on this world does not begin behind.
                    // The boot fact, deliberately -- a player in a single-player world has no
                    // session coming until they click Multiplayer, and the fan-out installs with
                    // it, so arming it under them would change a game nobody asked us to change.
                    coop::subsystems::Install(g_session);
                }
                if (inGameplayWorld) {
                    // The quick-slot bar's icon edge is not a session's business -- the game
                    // publishes its icon tables after its own post-load refresh whether or not
                    // anyone is connected, so a solo world loses the race exactly as a hosted one
                    // does. It rides the session tick when there is a session and this one when
                    // there is not; it latches per world either way. A live world gate, not the
                    // boot one: the ordinary player starts at the menu and loads from there, and
                    // that is the launch the bar is broken in.
                    coop::hotbar_icon_edge::Tick();
                }
                // The readout, OUTSIDE the world gate: it catches a dispatch that happens during
                // the load, so its watch has to be armed while the menu is still up. A no-op
                // unless its own row is set. The load-reroll watch has the same reason: a world
                // loaded from the menu before any session is seen from this tick only.
                coop::dev::hotbar_icon_probe::Tick();
                coop::dev::load_reroll_watch::Tick(g_session);
                // A client left at the menu by its host joins again when the rig says the host is back.
                coop::dev::rehost_rejoin::Tick(g_session);
                // [dev] The join-abort proof judges the abort here (after the stop + teardown) and, for
                // the world and inventory arms, where the player ended; the world arm then dials the rejoin. A
                // single enum read when off.
                coop::dev::join_abort_drill::OnNoSession(leaving);
            }
            // The roster shows a board in a world and none at the menu, which is a live question:
            // out of session it synthesises the local row, and at the menu there is nobody to show.
            if (running || inGameplayWorld) {
                coop::roster::Refresh();
            }
            // The copied join code's label and clear clocks: one compare while none is pending.
            coop::input::clipboard::Tick();
            // Always: the tail every composite runs, the menu-mode join's included.
            harness::pump::TickFrameTail();
        });
        // The fingerprint census in a task of its own, so another lane's fault in the composite cannot
        // starve it; posted only when a slice or a re-try is due.
        harness::fingerprint_census::PostIfDue();
        harness::pump::TickWatchdogs();
        if (running && ++tick % 120 == 0) {  // ~every 2 s at 60 Hz: stats for the LAN tests
            Post([] {
                UE_LOGI("net stats: state=%d sent=%llu recv=%llu puppet=%d",
                        static_cast<int>(g_session.state()),
                        static_cast<unsigned long long>(g_session.packetsSent()),
                        static_cast<unsigned long long>(g_session.packetsRecv()),
                        coop::puppet_drive::Puppet(1).valid() ? 1 : 0);
                // A memory heartbeat every ~30 s, so a log can tell a slow climb from a spike at
                // death.
                static int memTick = 0;
                if (++memTick % 15 == 0) {  // every 15th 2s-stats = ~30 s
                    PROCESS_MEMORY_COUNTERS_EX pmc{};
                    if (::GetProcessMemoryInfo(::GetCurrentProcess(),
                            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
                        UE_LOGI("mem: ws=%lluMB private=%lluMB peak-ws=%lluMB",
                                static_cast<unsigned long long>(pmc.WorkingSetSize >> 20),
                                static_cast<unsigned long long>(pmc.PrivateUsage >> 20),
                                static_cast<unsigned long long>(pmc.PeakWorkingSetSize >> 20));
                    }
                }
                if (void* lp = coop::players::Registry::Get().Local()) {
                    ue_wrap::FVector loc{};
                    const bool locRead = ue_wrap::engine::TryGetActorLocation(lp, loc);
                    ue_wrap::FRotator rot{};
                    const bool rotRead = ue_wrap::engine::TryGetActorRotation(lp, rot);
                    ue_wrap::FRotator cRot{};
                    if (void* c = ue_wrap::world_identity::LocalController()) cRot = ue_wrap::engine::GetControlRotation(c);
                    UE_LOGI("pos diag: local actor=(%.0f,%.0f,%.0f)%s actorYaw=%.1f%s ctrl(P=%.1f Y=%.1f)",
                            loc.X, loc.Y, loc.Z, locRead ? "" : " (unread)", rot.Yaw, rotRead ? "" : " (unread)",
                            cRot.Pitch, cRot.Yaw);
                }
                if (coop::puppet_drive::Puppet(1).valid()) {
                    ue_wrap::FVector p{};
                    const bool pRead = coop::puppet_drive::Puppet(1).TryGetLocation(p);
                    UE_LOGI("pos diag: puppet world=(%.0f,%.0f,%.0f)%s", p.X, p.Y, p.Z, pRead ? "" : " (unread)");
                }
            });
        }
        ::Sleep(running ? 16 : 50);  // 60 Hz pump when active; 20 Hz idle poll otherwise
    }
}

coop::net::Session& Session() {
    return g_session;
}

}  // namespace harness::session_runtime
