// coop/dev/join_abort_drill.cpp -- see coop/dev/join_abort_drill.h.

#include "coop/dev/join_abort_drill.h"

#include "coop/config/config.h"
#include "coop/dev/cover_watch.h"
#include "coop/dev/presented_frame.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/net/session.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/join_cover.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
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
namespace PC = coop::dev::posted_click;
namespace CW = coop::dev::cover_watch;
namespace JC = ui::join_cover;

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
std::atomic<bool> g_pressed{false};  // the press was posted at the arm's window
std::atomic<bool> g_heard{false};    // inventory arm: the wait itself read the Cancel
bool g_announceJudged = false;  // world arm: the post-abort announce-clear check passed
bool g_atMenu = false;          // world arm: the abort's end reached the menu with the browser
bool g_rejoinDialed = false;    // world arm: the rejoin ConnectDirect fired
bool g_rejoinSeen = false;      // world arm: the rejoin's join was seen active, so its end is an end
bool g_dialed = false;          // the join was dialed from the open browser
uint64_t g_endedMs = 0;         // world and inventory arms: when the ended join was first seen at the menu
// The browser drops an open asked for longer ago than 20 s (server_browser_native's kIntentTtlMs), so one that has not shown
// by now never will.
constexpr uint64_t kBrowserBoundMs = 25000;
uint64_t g_firstMs = 0;         // when the drill first looked for the browser to dial from
constexpr uint64_t kFirstBrowserBoundMs = 60000;   // the boot to the menu lies inside this one
std::atomic<bool> g_done{false};     // terminal: the verdict is printed, nothing more to do

// Where the press on the cover stands (game thread). Closed: the arm's window has not opened. Aim: walking the pointer
// onto Cancel. Landing: the button-down is posted. Clicked / Keyed: the click or the Escape is posted and the cover has
// not yet taken it. Taken: it has.
enum class Press { Closed, Aim, Landing, Clicked, Keyed, Taken };
Press g_press = Press::Closed;
PC::Aim g_aim;
uint32_t g_cancelsBefore = 0;  // the cover's Cancel count before the press
uint32_t g_keysBefore = 0;     // the window's count of Escape and Enter before the posted Escape
int g_waitTicks = 0;           // ticks with no button to aim at, with the Escape posted and not taken, or with a taken Cancel
int g_aimTicks = 0;            // ticks the pointer has not settled on the button
bool g_keySeen = false;        // the window has seen the posted Escape
// Ticks a button may be missing, a pointer unsettled, a posted Escape unseen, or a session running on after a taken
// Cancel, before the arm cannot be judged.
constexpr int kPressWaitTicks = 600;

const char* ArmName(Arm arm) {
    return arm == Arm::Download ? "download" : arm == Arm::World ? "world" : "inventory";
}

// Which kind of uncovered frame the count holds, in the verdict's words.
const char* UncoveredText(const CW::Count& c) {
    return c.offViewport > 0 ? "uncovered-present: the cover stood by our flag and not on the viewport after the press"
                             : "uncovered-present: a frame with no cover between the press and the menu";
}

// The end of every arm: the rig's verdict line, naming the arm.
void End(Arm arm, RV::Outcome outcome, const char* why) {
    RV::Say(kTag, outcome, "%s: %s", ArmName(arm), why);
    g_done = true;
}

// The end of an arm that the press or the cover decided.
void PressVerdict(Arm arm, RV::Outcome outcome, const char* why) {
    ui::native_pointer::Release();
    CW::Stop();
    End(arm, outcome, why);
}

// True on the tick the arm's window is open. The inventory arm ends here when it can no longer open.
bool WindowOpen(Arm arm, coop::net::Session* session) {
    if (arm == Arm::Download) {
        // Window A: the world blob is streaming and this client's apply blob is held; the host's
        // stall_world_stream_at_pct keeps us here so the press lands inside the window.
        return JP::CurrentPhase() == JP::Phase::Downloading && PIS::HasPendingApply();
    }
    if (arm == Arm::World) {
        // Window B: this client announced world-ready and the join is still active; the host's
        // hold_snapshot_sec keeps the stretch open.
        return coop::net_pump::HasAnnouncedWorldReady() && JP::Active();
    }
    // Window C: the world blob is in and the join waits for the per-player inventory, which the host's
    // hold_profile_blob keeps back. An inventory that is in stays in until the session ends, so the window
    // can no longer open.
    if (JP::Active() && PIS::HasPendingApply()) {
        PressVerdict(arm, RV::Outcome::Invalid,
                     "the inventory arrived, so there is no wait to press in (hold_profile_blob on the host?)");
        return false;
    }
    return JP::CurrentPhase() == JP::Phase::LoadingWorld && session && session->running();
}

// One tick of the press: Escape for the inventory arm, a posted click on the cover's Cancel for the others.
void DrivePress(Arm arm, coop::net::Session* session) {
    switch (g_press) {
    case Press::Aim: {
        if (arm == Arm::Inventory) {
            g_cancelsBefore = JC::CancelPresses();
            g_keysBefore = ui::native_keys::ModalKeysSeen();
            g_pressed = true;   // before the post: the wait may read the Cancel before the next tick
            if (!coop::dev::game_window::PostKeyPress(VK_ESCAPE)) {
                PressVerdict(arm, RV::Outcome::Invalid, "no game window to post Escape to");
                return;
            }
            g_press = Press::Keyed;
            g_waitTicks = 0;
            UE_LOGI("[JOIN-ABORT] inventory: posted Escape (phase=LoadingWorld, no apply blob)");
            return;
        }
        void* const button = JC::CancelButton();
        if (!button) {
            if (++g_waitTicks > kPressWaitTicks)
                PressVerdict(arm, RV::Outcome::Invalid, "the cover shows no Cancel to press");
            return;
        }
        switch (PC::AimAtWidget(g_aim, button)) {
        case PC::Aimed::Wait:
            if (++g_aimTicks > kPressWaitTicks)
                PressVerdict(arm, RV::Outcome::Invalid, "the pointer never settled on the cover's Cancel");
            return;
        case PC::Aimed::NoWindow: PressVerdict(arm, RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered: PressVerdict(arm, RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On: break;
        }
        g_cancelsBefore = JC::CancelPresses();
        if (arm == Arm::World) CW::Start(/*endAtMenu=*/true);   // every frame to the menu world is to be covered
        switch (PC::PostDown(g_aim, button)) {
        case PC::Pressed::Sent: g_press = Press::Landing; return;
        case PC::Pressed::NoWindow: PressVerdict(arm, RV::Outcome::Invalid, "the press could not be posted to the game window"); return;
        case PC::Pressed::Moved: break;
        }
        if (++g_aimTicks > kPressWaitTicks)
            PressVerdict(arm, RV::Outcome::Invalid, "the cover's Cancel moved from under every aim");
        return;
    }
    case Press::Landing: {
        void* const button = JC::CancelButton();
        if (!button) {
            PressVerdict(arm, RV::Outcome::Invalid, "the cover's Cancel went away under the press");
            return;
        }
        switch (PC::AwaitPress(g_aim, button, "the cover's Cancel")) {
        case PC::Landing::Wait: return;
        case PC::Landing::Lost: g_press = Press::Aim; return;
        case PC::Landing::GaveUp: PressVerdict(arm, RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        g_pressed = true;
        PC::PostUp(g_aim);
        g_press = Press::Clicked;
        g_waitTicks = 0;
        UE_LOGI("[JOIN-ABORT] %s: clicked the cover's Cancel", ArmName(arm));
        return;
    }
    case Press::Clicked: {
        if (JC::CancelPresses() != g_cancelsBefore) {
            g_press = Press::Taken;
            g_waitTicks = 0;
            ui::native_pointer::Release();
            return;
        }
        if (!PC::ClickHandled(g_aim)) {
            if (++g_waitTicks > kPressWaitTicks)
                PressVerdict(arm, RV::Outcome::Invalid, "the click never left the game window's queue");
            return;
        }
        const char* const lost = PC::LostClick();
        PressVerdict(arm, lost ? RV::Outcome::Invalid : RV::Outcome::Fail,
                     lost ? lost : "the click on the cover's Cancel did not cancel");
        return;
    }
    case Press::Keyed:
        if (JC::CancelPresses() != g_cancelsBefore) {
            g_press = Press::Taken;
        } else if (ui::native_keys::ModalKeysSeen() != g_keysBefore) {
            // The window saw it and handed it on; the surface takes it on the game thread, a tick behind at most.
            if (!g_keySeen) {
                g_keySeen = true;
                g_waitTicks = 0;   // the ticks before were the window's wait, not the surface's
            }
            if (++g_waitTicks > 2) PressVerdict(arm, RV::Outcome::Fail, "Escape did not cancel the join");
        } else if (++g_waitTicks > kPressWaitTicks) {
            PressVerdict(arm, RV::Outcome::Invalid, "the posted Escape never reached the window");
        }
        return;
    case Press::Taken:
        // The session's end is judged in OnNoSession. One that runs on tells nothing, so only a bound can end it; the
        // inventory arm has its own (OnInventoryBoundExpired).
        if (arm == Arm::Inventory || g_atMenu || !session || !session->running()) return;
        if (++g_waitTicks > kPressWaitTicks)
            PressVerdict(arm, RV::Outcome::Invalid,
                         JP::Active() ? "the cover took the Cancel and the join runs on"
                                      : "the join completed under the press, so the Cancel only lifted the cover");
        return;
    case Press::Closed:
        return;
    }
}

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

    if (JP::Active()) {
        g_joinSeen = true;
        if (g_rejoinDialed) g_rejoinSeen = true;
    }

    // The rejoin's success (world arm): the second join reaches world-ready.
    if (g_rejoinDialed && coop::net_pump::HasAnnouncedWorldReady()) {
        End(arm, RV::Outcome::Pass, "covered to the menu, the join's state cleared, and a second join reached the world");
        return;
    }

    // World arm: a frame with no cover between the press and the menu world is said at once.
    if (arm == Arm::World && g_press != Press::Closed && !g_atMenu) {
        CW::CheckViewport();
        const CW::Count c = CW::Read();
        if (c.uncovered > 0) {
            PressVerdict(arm, RV::Outcome::Fail, UncoveredText(c));
            return;
        }
    }

    if (g_press == Press::Closed) {   // one press per run
        if (!WindowOpen(arm, session)) {
            // A join that completed first leaves a running session, which OnNoSession never sees.
            if (!g_done && g_joinSeen && !JP::Active() && session && session->running())
                End(arm, RV::Outcome::Invalid, "the join completed before its press window opened (the host's hold is off?)");
            return;
        }
        g_press = Press::Aim;
    }
    DrivePress(arm, session);
}

void OnInventoryWaitEnded(bool heard) {
    if (WhichArm() != Arm::Inventory || !g_pressed || g_done) return;
    g_heard = heard;
    if (heard) return;   // where the player ends is judged once the session is gone
    End(Arm::Inventory, RV::Outcome::Invalid, "the join ended by itself before the wait read the Cancel");
}

void OnInventoryBoundExpired() {
    if (WhichArm() != Arm::Inventory || !g_pressed || g_done) return;
    End(Arm::Inventory, RV::Outcome::Fail, "the wait for the inventory ran to its bound after the Cancel");
}

bool WaitIgnoresAbort() {
    static const bool sRed = coop::config::ResolveFlag(::coop::config_registry::rows::join_abort_red);
    return sRed;
}

bool SkipsCoverOnWayOut() { return WhichArm() == Arm::World && WaitIgnoresAbort(); }

void OnBoot() {
    // The 'world' arm is the one that counts presented frames.
    if (WhichArm() == Arm::World) coop::dev::presented_frame::Need("cover_watch/join_abort_drill");
}

void OnNoSession(bool leaving) {
    const Arm arm = WhichArm();
    if (arm == Arm::Off || g_done) return;

    // The no-session branch (so nothing is running) with no press yet: the window the arm needed never
    // opened -- the host knob was not set, or the join ended first. Guarded by g_joinSeen so the menu
    // before the first join is not judged, and by !Active() so a join still in flight is not.
    if (!g_pressed) {
        // At a menu with the browser open the drill joins as a player does, from there: the cover it presses is a
        // browser join's, and the end it judges puts the player back.
        if (!g_dialed && !g_joinSeen) {
            if (JP::Active()) return;
            if (!ui::server_browser_surface::IsOpen()) {
                const uint64_t now = ::GetTickCount64();
                if (g_firstMs == 0) g_firstMs = now;
                if (now - g_firstMs > kFirstBrowserBoundMs)
                    End(arm, RV::Outcome::Invalid, "no browser opened to dial from: run the client at the menu with browser_autoopen");
                return;
            }
            g_dialed = true;
            if (!DialHost()) {
                End(arm, RV::Outcome::Invalid, "the dial from the open browser was not accepted");
            }
            return;
        }
        if (g_joinSeen && !JP::Active()) {
            End(arm, RV::Outcome::Invalid, "the join ended before its press window");
        }
        return;
    }

    // A session that ended with the press not taken ended by itself: nothing here is the Cancel's work.
    if (JC::CancelPresses() == g_cancelsBefore) {
        PressVerdict(arm, RV::Outcome::Invalid, "the join ended before the cover took the press");
        return;
    }

    // Pressed, and no session now runs: EndClientSession stopped it and ran TearDownSession before
    // this branch. Judge the teardown by what it owed, on the post-teardown state.
    if (arm == Arm::Download) {
        // The per-player apply blob must be gone (the teardown's DisconnectAll clears it). On the bytes
        // before the seam the abort only Stop()'d, so the blob survives and the next join inherits it.
        // No rejoin leg: the host's stall hits every joiner.
        if (!PIS::HasPendingApply()) End(arm, RV::Outcome::Pass, "the Cancel ended the join and its inventory went with it");
        else End(arm, RV::Outcome::Fail, "apply-blob-survived: the aborted join's inventory is still held");
        return;
    }

    // World arm. First, the world-ready announce state must be clear after the stop (the teardown's
    // ForgetWorldReadyAnnounce). On the bytes before the seam it stays stale.
    if (arm == Arm::World && !g_announceJudged) {
        if (coop::net_pump::HasAnnouncedWorldReady()) {
            End(arm, RV::Outcome::Fail, "announce-stale: the world-ready announce outlived the join");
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
            End(arm, RV::Outcome::Fail, "stayed-in-world: the session ended and the player stayed in a world");
            return;
        }
        if (!ui::server_browser_surface::IsOpen()) {
            const uint64_t now = ::GetTickCount64();
            if (g_endedMs == 0) g_endedMs = now;
            if (now - g_endedMs < kBrowserBoundMs) return;
            End(arm, g_dialed ? RV::Outcome::Fail : RV::Outcome::Invalid,
                    g_dialed ? "the join ended at the menu and the browser it was dialed from never opened again"
                             : "the join was not dialed from the browser, and none opened after it: run the client at the menu");
            return;
        }
        if (arm == Arm::World) {
            // The cover stood from the press to here: the count stopped as the menu world was first read.
            const CW::Count c = CW::Read();
            if (c.uncovered > 0) {
                PressVerdict(arm, RV::Outcome::Fail, UncoveredText(c));
                return;
            }
            if (c.presents == 0) {
                PressVerdict(arm, RV::Outcome::Invalid, "no frame was presented from the press to the menu");
                return;
            }
            UE_LOGI("[JOIN-ABORT] world: %u frames from the press to the menu, all covered", c.presents);
        }
        if (arm == Arm::Inventory) {
            if (g_heard)
                End(arm, RV::Outcome::Pass, "the wait read the Cancel and ended the join; at the main menu with the browser");
            else
                End(arm, RV::Outcome::Invalid, "the join ended, but not in the wait for the inventory");
            return;
        }
        UE_LOGI("[JOIN-ABORT] world: at the menu with the browser after the abort -- rejoining");
        g_atMenu = true;
    }

    // Then dial the host again (once), as rehost_rejoin does; the pass is the second world-ready, noted
    // in OnFrameTail. The start it queues is drained by the play loop's no-session block.
    if (!g_rejoinDialed) {
        g_rejoinDialed = true;
        if (!DialHost()) End(arm, RV::Outcome::Fail, "the second join was refused at the dial");
        return;
    }
    // The first join from this very browser was accepted and got into the world, so one that ends short of it is the
    // abort's work.
    if (g_rejoinSeen && !JP::Active()) End(arm, RV::Outcome::Fail, "the second join ended before its world");
}

}  // namespace coop::dev::join_abort_drill
