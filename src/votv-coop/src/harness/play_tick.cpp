// harness/play_tick.cpp -- see harness/play_tick.h.

#include "harness/play_tick.h"

#include "harness/compat_boot.h"
#include "harness/fingerprint_census.h"
#include "harness/pump.h"
#include "harness/sdk_check.h"

#include "coop/dev/hotbar_icon_probe.h"
#include "coop/dev/join_abort_drill.h"
#include "coop/dev/load_reroll_watch.h"
#include "coop/dev/rehost_rejoin.h"
#include "coop/dev/solo_tilde_drill.h"
#include "coop/dev/world_cheats_drill.h"
#include "coop/input/clipboard.h"
#include "coop/items/hotbar_icon_edge.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/net_pump.h"
#include "coop/session/subsystems.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/walk_timer.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>

namespace harness::play_tick {
namespace {

// The loop's facts, published by the timeline thread.
std::atomic<bool> g_bootedIntoGameplay{false};
std::atomic<bool> g_leaving{false};

// The compatibility checks -- sdk_check's names and the fingerprint census's bytecode -- run once a process, in its
// first gameplay world, whatever route led there: a launcher scenario, or a player's own launch that loads or joins
// from the menu. They are the player's check: started only by the test scenarios, a player never had them. A
// degraded world identity reads as a gameplay world (below), which on a changed build is the launch to check.
// Game thread; posted, so a fault in either cannot take the frame's body with it.
void StartCompatChecksOnce() {
    static bool s_started = false;
    if (s_started) return;
    // The checks find classes through the object index, which applies a world load's events over several
    // drains (145,922 queued at one load, measured): until it has caught up a loaded class reads as missing.
    if (ue_wrap::object_index::Backlog() != 0) return;
    s_started = true;
    ue_wrap::game_thread::Post([] {
        ue_wrap::ScopedWalkTimer walk("compat checks start");
        harness::fingerprint_census::Run();  // its pending line becomes its progress; the boot marked both pending
        harness::sdk_check::Run();
    });
}

}  // namespace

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

void SetBootedIntoGameplay(bool bootedIntoGameplay) {
    g_bootedIntoGameplay.store(bootedIntoGameplay, std::memory_order_release);
}

void SetLeaving(bool leaving) { g_leaving.store(leaving, std::memory_order_release); }

void Run(coop::net::Session& session) {
    // One live answer per tick, on the game thread, which is where the world memo refreshes; every
    // consumer below that names a STATE reads these rather than the boot parameter.
    const bool running = session.running();
    const bool inGameplayWorld = InGameplayWorld();
    harness::compat_boot::RefreshIfScansMoved();  // a scan decided since the boot's report
    if (inGameplayWorld) StartCompatChecksOnce();
    // [dev] The solo tilde drill, in a world with or without a session; a latched flag read when off.
    coop::dev::solo_tilde_drill::Tick(running ? &session : nullptr);
    coop::dev::world_cheats_drill::Tick(running ? &session : nullptr);  // [dev] the cheats switch drill, alone too
    if (running) {
        coop::net_pump::Tick(session);
    } else {
        // The script-gate hold ends with the session's teardown -- TearDownSession ->
        // DisconnectAll releases it, whatever stopped the session -- so this branch leaves it
        // alone. A faulted teardown that left it held is the faulting module's to name, not this
        // tick's to paper over half-cleared state.
        if (g_bootedIntoGameplay.load(std::memory_order_acquire)) {
            // A run that auto-loaded its own world and may yet be joined: keep the coop
            // observers armed so a session starting on this world does not begin behind.
            // The boot fact, deliberately -- a player in a single-player world has no
            // session coming until they click Multiplayer, and the fan-out installs with
            // it, so arming it under them would change a game nobody asked us to change.
            coop::subsystems::Install(session);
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
        coop::dev::load_reroll_watch::Tick(session);
        // A client left at the menu by its host joins again when the rig says the host is back.
        coop::dev::rehost_rejoin::Tick(session);
        // [dev] The join-abort proof judges the abort here (after the stop + teardown) and, for
        // the world and inventory arms, where the player ended; the world arm then dials the rejoin. A
        // single enum read when off.
        coop::dev::join_abort_drill::OnNoSession(g_leaving.load(std::memory_order_acquire));
    }
    // The roster shows a board in a world and none at the menu, which is a live question:
    // out of session it synthesises the local row, and at the menu there is nobody to show.
    if (running || inGameplayWorld) {
        coop::roster::Refresh();
    }
    // The copied join code's label and clear clocks: one compare while none is pending.
    coop::input::clipboard::Tick();
    // Always: the tail every phase's frame runs, the menu-mode join's included.
    harness::pump::TickFrameTail();
}

}  // namespace harness::play_tick
