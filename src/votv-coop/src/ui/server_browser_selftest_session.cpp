// ui/server_browser_selftest_session.cpp -- see ui/server_browser_selftest_session.h.

#include "ui/server_browser_selftest_session.h"
#include "ui/server_browser_selftest_include.h"

#include "ui/host_session_settings.h"   // step two, and what NEXT must open
#include "ui/host_window_native.h"      // ...and the window it leaves

#include "coop/net/lobby_password.h"    // kGeneratedLength -- what a minted password measures
#include "coop/net/master_slots.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>

namespace ui::server_browser_selftest::session {
namespace {

namespace U = ue_wrap::umg;

// Password length sampled before the lock click, so the verify step knows whether a mint was due
// (the box was empty) or keeping the value is the right outcome.
int g_lockPwLenBefore   = 0;
// And whether the lock was already on: a click on an already-locked row is a no-op by design,
// indistinguishable from a dead click without this.
bool g_lockWasLockedBefore = false;
// The session phase has seen the version warning in THIS run. A gate, unlike the other per-run
// values here, which their own phase overwrites before reading: so Arm resets it.
bool     g_sessWarned        = false;

}  // namespace

void Reset() { g_sessWarned = false; }

Move Run(int step, const Frame& f) {
    const uint64_t nowMs = f.nowMs;
    uint64_t& holdUntilMs = f.holdUntilMs;
    switch (step) {
        case kSessOpen:
            ui::host_window_native::Open();
            UE_LOGW("host_session_settings: SESSION -- reopened the hosting window to drive "
                    "Next, the only door into step two");
            break;
        case kSessNextMove: {
            void* n = ui::host_window_native::NextButton();
            ue_wrap::FVector2D tl{}, sz{};
            if (!ui::host_window_native::IsOpen() || !n ||
                !U::WidgetScreenRect(n, tl, sz) || sz.X < 1.f) {
                UE_LOGE("host_session_settings: SESSION SKIP -- the hosting window is %s and "
                        "its Next button %s, so whether step two can be REACHED is "
                        "UNMEASURED. That is not a pass: step two is the only caller of "
                        "HostWithSave, so an unreachable one means nothing can be hosted.",
                        ui::host_window_native::IsOpen() ? "open" : "CLOSED",
                        n ? "has no readable rect" : "does not exist");
                return End();
            }
            PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f);
            UE_LOGW("host_session_settings: NEXT at desktop (%.0f,%.0f) %.0fx%.0f -- clicking it",
                    tl.X, tl.Y, sz.X, sz.Y);
            break;
        }
        case kSessNextDown:
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        case kSessNextUp:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            break;
        case kSessVerify: {
            // Both halves, as in the HOST LINK phase: step two up and step one gone; if step one
            // were still showing, its Back would restore an index that is now ours.
            const bool up   = ui::host_session_settings::IsOpen();
            const bool gone = !ui::host_window_native::IsOpen();
            // The selected save is of another game version: the first Next must stop at the warning
            // and open nothing, and the second must go through. Seen once, then Next is pressed again.
            if (!up && !g_sessWarned && ui::host_window_native::VersionWarningUp()) {
                g_sessWarned = true;
                UE_LOGW("host_window_native: VERSION WARNING PASS -- a real click on Next with a save "
                        "of another game version selected opened nothing and raised the warning; "
                        "pressing Next again");
                holdUntilMs = nowMs + kShotHoldMs;
                return Jump(kSessWarnHold);   // set, not "minus one": the step before it is a hold too
            }
            if (up && gone)
                UE_LOGW("host_session_settings: SESSION PASS -- a real click on Next opened "
                        "the session-settings window and closed the hosting one. The two-step "
                        "hosting flow is walkable end to end.");
            else
                UE_LOGE("host_session_settings: SESSION FAIL -- after a real click on Next: "
                        "settings open=%d, hosting window closed=%d. Both must be true.",
                        up ? 1 : 0, gone ? 1 : 0);
            if (!up) return End();
            {
                const std::string chosen = coop::net::master_slots::Selected().label;
                const bool wantLine = chosen == coop::net::master_slots::kCustomLabel;
                const std::optional<bool> line = ui::host_session_settings::MasterLineShown();
                if (line.has_value() && *line == wantLine)
                    UE_LOGW("host_session_settings: SESSION MASTER PASS -- the recap line is %s "
                            "with '%s' chosen in the browser", wantLine ? "shown" : "hidden",
                            chosen.c_str());
                else
                    UE_LOGE("host_session_settings: SESSION MASTER FAIL -- the recap line reads "
                            "shown=%d (unread=%d) while '%s' is chosen and it must be %s",
                            line.value_or(false) ? 1 : 0, line.has_value() ? 0 : 1, chosen.c_str(),
                            wantLine ? "shown" : "hidden");
            }
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kSessShotHold:
            if (nowMs < holdUntilMs) return Hold();
            // Past the warning hold below: that state sits between this one and the lock phases.
            return Jump(kSessLockMove - 1);
        case kSessWarnHold:
            if (nowMs < holdUntilMs) return Hold();
            return Jump(kSessNextMove - 1);   // the second Next: "launch anyways"
        case kSessLockMove: {
            void* row = ui::host_session_settings::LockRow();
            ue_wrap::FVector2D tl{}, sz{};
            if (!row || !U::WidgetScreenRect(row, tl, sz) || sz.Y < 1.f) {
                UE_LOGE("host_session_settings: LOCK SKIP -- the \"Password required\" row %s, "
                        "so whether the lock can be turned on is UNMEASURED",
                        row ? "has no readable rect" : "does not exist");
                return End();
            }
            PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f);
            // The length before the click decides which claim the verify step can make: SetLocked
            // mints only into an empty box, so on a rig that has hosted before the field is
            // restored from the ini and this click mints nothing.
            g_lockPwLenBefore = ui::host_session_settings::PasswordLength();
            g_lockWasLockedBefore = ui::host_session_settings::Locked();
            UE_LOGW("host_session_settings: LOCK row at desktop (%.0f,%.0f) %.0fx%.0f "
                    "(locked=%d, password length=%d before) -- clicking it",
                    tl.X, tl.Y, sz.X, sz.Y,
                    ui::host_session_settings::Locked() ? 1 : 0, g_lockPwLenBefore);
            break;
        }
        case kSessLockDown:
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        case kSessLockUp:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            break;
        case kSessLockVerify: {
            // Two claims, because the row lighting up is not the feature: the click both set the
            // lock and minted a value, so a padlock over an empty box fails here rather than in
            // front of a player. The length is asserted, never the characters, and the expected
            // length is asked for, not written down here: a literal reported a working feature as
            // broken when the mint was shortened.
            const bool locked = ui::host_session_settings::Locked();
            const int  len    = ui::host_session_settings::PasswordLength();
            const int  want   = coop::net::lobby_password::kGeneratedLength;
            const bool minted = (g_lockPwLenBefore == 0);
            const int  expect = minted ? want : g_lockPwLenBefore;
            // And the lock must have actually moved: without this term the no-mint arm passes a
            // click that did nothing (a non-empty box with net.lobby_locked=1 opens already locked,
            // and SetLocked returns at its first line), which is the arm every rig that has hosted
            // before runs.
            const bool turnedOn = !g_lockWasLockedBefore;
            if (locked && turnedOn && len == expect)
                UE_LOGW("host_session_settings: LOCK PASS -- a real click on \"Password "
                        "required\" turned the lock on and %s. The host never has to invent "
                        "one.", minted
                            ? "minted a fresh password on the spot"
                            : "KEPT the password already in the box (no mint was due -- the "
                              "box was not empty, which is the documented behaviour)");
            else
                UE_LOGE("host_session_settings: LOCK FAIL -- after a real press-release on the "
                        "lock row: locked=%d (was %d), password length=%d, expected %d (%s). A "
                        "lock with no secret behind it is a padlock that lies to the host; a "
                        "lock that was already on measures nothing about the click.",
                        locked ? 1 : 0, g_lockWasLockedBefore ? 1 : 0, len, expect,
                        minted ? "a fresh mint was due" : "the existing value should have been kept");
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kSessLockHold:
            if (nowMs < holdUntilMs) return Hold();
            break;
        case kSessBackMove: {
            void* b = ui::host_session_settings::BackButton();
            ue_wrap::FVector2D tl{}, sz{};
            if (!b || !U::WidgetScreenRect(b, tl, sz) || sz.X < 1.f) {
                UE_LOGE("host_session_settings: SESSION BACK SKIP -- the Back button %s. With "
                        "no X on any of these windows it is the only POINTER way out, so this "
                        "is not a pass.", b ? "has no readable rect" : "does not exist");
                return End();
            }
            PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f);
            break;
        }
        case kSessBackDown:
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        case kSessBackUp:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            break;
        case kSessBackVerify: {
            // Back goes to step one, not the main menu, and that is the whole claim; restoring the
            // switcher index alone is not enough, since the hosting window tracks its own shown
            // flag, so this asserts the flag and the index agree.
            const bool ours = ui::host_session_settings::IsOpen();
            const bool back = ui::host_window_native::IsOpen();
            if (!ours && back)
                UE_LOGW("host_session_settings: SESSION BACK PASS -- Back closed step two and "
                        "returned to step one, which is live again (not merely re-indexed).");
            else
                UE_LOGE("host_session_settings: SESSION BACK FAIL -- settings still open=%d, "
                        "hosting window live=%d. Back must land the player back on step one "
                        "with that window listening, or the flow is one-way.",
                        ours ? 1 : 0, back ? 1 : 0);
            ui::host_window_native::Close();
            return Jump(include::kReopen);   // the include phases run on a browser they re-open
        }
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::session
