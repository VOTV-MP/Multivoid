// coop/dev/join_abort_drill.cpp -- see coop/dev/join_abort_drill.h.

#include "coop/dev/join_abort_drill.h"

#include "coop/config/config.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/net/session.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/server_browser_surface.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::dev::join_abort_drill {
namespace {

namespace JP = coop::join_progress;
namespace PIS = coop::player_inventory_sync;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "join-abort";  // the inventory arm's verdict tag

enum class Arm { Off, Download, World, Inventory };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::join_abort);
        if (s == "download") return Arm::Download;
        if (s == "world") return Arm::World;
        if (s == "inventory") return Arm::Inventory;
        return Arm::Off;
    }();
    return a;
}

// Game thread state (the pump composite / PostMenuTick composite), except g_pressed, g_heard and g_done, which the
// inventory wait's two ends read and set on the thread driving the join.
bool g_joinSeen = false;        // a join became active once -- so an end before a press is judged, not idle
std::atomic<bool> g_pressed{false};  // Cancel pressed at the arm's window
std::atomic<bool> g_heard{false};    // inventory arm: the wait itself read the Cancel
bool g_announceJudged = false;  // world arm: the post-abort announce-clear check passed
bool g_atMenu = false;          // world arm: the abort's end reached the menu with the browser
bool g_rejoinDialed = false;    // world arm: the rejoin ConnectDirect fired
bool g_dialed = false;          // inventory arm: the join was dialed from the open browser
uint64_t g_endedMs = 0;         // inventory arm: when the ended join was first seen at the menu
// The browser drops an open asked for longer ago than 20 s (server_browser_native's kIntentTtlMs), so one that has not shown
// by now never will.
constexpr uint64_t kBrowserBoundMs = 25000;
std::atomic<bool> g_done{false};     // terminal: the verdict is printed, nothing more to do

bool DialHost() {
    const std::string addr = coop::config::ResolveString(::coop::config_registry::rows::net_peer) + ":" +
                             std::to_string(coop::config::ResolveInt(::coop::config_registry::rows::net_port));
    const bool accepted = coop::session_manager::ConnectDirect(addr);
    UE_LOGI("[JOIN-ABORT] dialing %s (accepted=%d)", ue_wrap::log::Addr(addr).c_str(), accepted ? 1 : 0);
    return accepted;
}

}  // namespace

void OnFrameTail(coop::net::Session* session) {
    const Arm arm = WhichArm();
    if (arm == Arm::Off || g_done) return;

    if (JP::Active()) g_joinSeen = true;

    // The rejoin's success (world arm): the second join reaches world-ready.
    if (g_rejoinDialed && coop::net_pump::HasAnnouncedWorldReady()) {
        UE_LOGI("[JOIN-ABORT] rejoin PASS");
        g_done = true;
        return;
    }

    if (g_pressed) return;  // one press per run

    if (arm == Arm::Download) {
        // Window A: the world blob is streaming and this client's apply blob is held; the host's
        // stall_world_stream_at_pct keeps us here so the press lands inside the window.
        if (JP::CurrentPhase() == JP::Phase::Downloading && PIS::HasPendingApply()) {
            JP::RequestCancel();
            g_pressed = true;
            UE_LOGI("[JOIN-ABORT] download: pressed Cancel (phase=Downloading, apply blob held)");
        }
    } else if (arm == Arm::World) {
        // Window B: this client announced world-ready and the join is still active; the host's
        // hold_snapshot_sec keeps the stretch open.
        if (coop::net_pump::HasAnnouncedWorldReady() && JP::Active()) {
            JP::RequestCancel();
            g_pressed = true;
            UE_LOGI("[JOIN-ABORT] world: pressed Cancel (announced world-ready, join active)");
        }
    } else {  // Arm::Inventory
        // Window C: the world blob is in and the join waits for the per-player inventory, which the host's
        // hold_profile_blob keeps back. An inventory that is in stays in until the session ends, so the window
        // can no longer open.
        if (JP::Active() && PIS::HasPendingApply()) {
            RV::Say(kTag, RV::Outcome::Invalid,
                    "the inventory arrived, so there is no wait to press in (hold_profile_blob on the host?)");
            g_done = true;
        } else if (JP::CurrentPhase() == JP::Phase::LoadingWorld && session && session->running()) {
            g_pressed = true;
            JP::RequestCancel();
            UE_LOGI("[JOIN-ABORT] inventory: pressed Cancel (phase=LoadingWorld, no apply blob)");
        }
    }
}

void OnInventoryWaitEnded(bool heard) {
    if (WhichArm() != Arm::Inventory || !g_pressed || g_done) return;
    g_heard = heard;
    if (heard) return;   // where the player ends is judged once the session is gone
    RV::Say(kTag, RV::Outcome::Invalid, "the join ended by itself before the wait read the Cancel");
    g_done = true;
}

void OnInventoryBoundExpired() {
    if (WhichArm() != Arm::Inventory || !g_pressed || g_done) return;
    RV::Say(kTag, RV::Outcome::Fail, "the wait for the inventory ran to its bound after the Cancel");
    g_done = true;
}

bool WaitIgnoresAbort() {
    static const bool sRed = coop::config::ResolveFlag(::coop::config_registry::rows::join_abort_red);
    return sRed;
}

void OnNoSession(bool leaving) {
    const Arm arm = WhichArm();
    if (arm == Arm::Off || g_done) return;

    // The no-session branch (so nothing is running) with no press yet: the window the arm needed never
    // opened -- the host knob was not set, or the join ended first. Guarded by g_joinSeen so the menu
    // before the first join is not judged, and by !Active() so a join still in flight is not.
    if (!g_pressed) {
        // The inventory arm joins as a player does, from the open browser: the end it judges puts the player back there.
        if (arm == Arm::Inventory && !g_dialed && !g_joinSeen) {
            if (!ui::server_browser_surface::IsOpen() || JP::Active()) return;
            g_dialed = true;
            if (!DialHost()) {
                RV::Say(kTag, RV::Outcome::Invalid, "the dial from the open browser was not accepted");
                g_done = true;
            }
            return;
        }
        if (g_joinSeen && !JP::Active()) {
            if (arm == Arm::Inventory)
                RV::Say(kTag, RV::Outcome::Invalid, "the join ended before its press window");
            else
                UE_LOGW("[JOIN-ABORT] %s INCONCLUSIVE: the join ended before its press window",
                        arm == Arm::Download ? "download" : "world");
            g_done = true;
        }
        return;
    }

    // Pressed, and no session now runs: EndClientSession stopped it and ran TearDownSession before
    // this branch. Judge the teardown by what it owed, on the post-teardown state.
    if (arm == Arm::Download) {
        // The per-player apply blob must be gone (the teardown's DisconnectAll clears it). On the bytes
        // before the seam the abort only Stop()'d, so the blob survives and the next join inherits it.
        if (!PIS::HasPendingApply())
            UE_LOGI("[JOIN-ABORT] download PASS");
        else
            UE_LOGE("[JOIN-ABORT] download FAIL: apply-blob-survived");
        g_done = true;  // no rejoin leg: the host's stall hits every joiner
        return;
    }

    // World arm. First, the world-ready announce state must be clear after the stop (the teardown's
    // ForgetWorldReadyAnnounce). On the bytes before the seam it stays stale.
    if (arm == Arm::World && !g_announceJudged) {
        if (coop::net_pump::HasAnnouncedWorldReady()) {
            UE_LOGE("[JOIN-ABORT] world FAIL: announce-stale");
            g_done = true;  // red: no rejoin
            return;
        }
        UE_LOGI("[JOIN-ABORT] world: announce cleared after the abort");
        g_announceJudged = true;
    }

    // World and inventory arms. Then where the player ended: the abort leaves the host's world for the menu, where the
    // browser opens.
    // The first pass here comes after the stop site returned, so a leave the end began is already under way;
    // on bytes where the end begins none, that pass finds the world standing and nothing leaving it. Waits
    // while a leave runs, or while the menu stands and the browser has not shown yet.
    if (!g_atMenu) {
        namespace WI = ue_wrap::world_identity;
        const WI::WorldKind kind = WI::CurrentWorldKind();
        if (kind != WI::WorldKind::Other) {
            if (leaving) return;
            if (arm == Arm::Inventory)
                RV::Say(kTag, RV::Outcome::Fail, "the session ended and the player stayed in a world");
            else
                UE_LOGE("[JOIN-ABORT] world FAIL: stayed-in-world");
            g_done = true;
            return;
        }
        if (!ui::server_browser_surface::IsOpen()) {
            if (arm != Arm::Inventory) return;
            const uint64_t now = ::GetTickCount64();
            if (g_endedMs == 0) g_endedMs = now;
            if (now - g_endedMs < kBrowserBoundMs) return;
            RV::Say(kTag, g_dialed ? RV::Outcome::Fail : RV::Outcome::Invalid,
                    g_dialed ? "the join ended at the menu and the browser it was dialed from never opened again"
                             : "the join was not dialed from the browser, and none opened after it: run the client at the menu");
            g_done = true;
            return;
        }
        if (arm == Arm::Inventory) {
            if (g_heard)
                RV::Say(kTag, RV::Outcome::Pass, "the wait read the Cancel and ended the join; at the main menu with the browser");
            else
                RV::Say(kTag, RV::Outcome::Invalid, "the join ended, but not in the wait for the inventory");
            g_done = true;
            return;
        }
        UE_LOGI("[JOIN-ABORT] world: at the menu with the browser after the abort -- rejoining");
        g_atMenu = true;
    }

    // Then dial the host again (once), as rehost_rejoin does; the pass is the second world-ready, noted
    // in OnFrameTail. The start it queues is drained by the play loop's no-session block.
    if (!g_rejoinDialed) {
        DialHost();
        g_rejoinDialed = true;
    }
}

}  // namespace coop::dev::join_abort_drill
