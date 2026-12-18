// ui/server_browser_selftest_include.cpp -- see ui/server_browser_selftest_include.h.

#include "ui/server_browser_selftest_include.h"

#include "ui/server_browser_actions.h"   // LastOutcome -- what the double click decided
#include "ui/server_browser_filter.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_rows.h"
#include "ui/server_browser_table.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/lobby_client.h"
#include "coop/session/session_manager.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace ui::server_browser_selftest::include {
namespace {

namespace U    = ue_wrap::umg;
namespace rows = ui::server_browser_rows;
namespace F   = ui::server_browser_filter;
namespace sm  = coop::session_manager;
using Row = coop::net::lobby::LobbyRow;

constexpr uint64_t kSettleMs    = 3000;   // how long a click may take to show before the verdict is FAIL
constexpr uint64_t kAimSettleMs = 200;    // the game reads a cursor move on its own tick: a press waits this long
constexpr uint64_t kClickGapMs  = 80;     // between the halves of a double click, well inside the system's double-click time

constexpr F::Include kBoxes[] = {F::Include::Locked, F::Include::Full, F::Include::NoGuests, F::Include::OtherVersions};

F::Include g_box        = F::Include::Locked;
int        g_before     = 0;   // the rows the list matches before the first click
int        g_after      = 0;   // ...and what they must be after it
std::string g_dblId;           // the full server's lobby id the double click aims at
int         g_dblIndex  = -1;
bool        g_reopened  = false;

bool InClass(const Row& r, F::Include c) {
    switch (c) {
    case F::Include::NoGuests: return r.playersCur <= 1;
    case F::Include::Full: return r.Full();
    case F::Include::Locked: return r.locked;
    case F::Include::OtherVersions:
        return sm::VersionMismatchTier(r.game, r.proto, r.gameBuild) != sm::VersionTier::Compatible;
    }
    return false;
}

// How many of `all` the boxes leave in, with `flip` standing at the opposite of its stored state.
int Kept(const std::vector<Row>& all, F::Include flip, bool flipped) {
    int kept = 0;
    for (const Row& r : all) {
        bool left = false;
        for (const F::Include c : kBoxes) {
            const bool on = (c == flip && flipped) ? !F::Includes(c) : F::Includes(c);
            if (!on && InClass(r, c)) left = true;
        }
        if (!left) ++kept;
    }
    return kept;
}

bool AimAt(void* w, const char* verdict, const char* what) {
    ue_wrap::FVector2D tl{}, sz{};
    if (!w || !U::WidgetScreenRect(w, tl, sz) || sz.X < 1.f || sz.Y < 1.f) {
        UE_LOGE("server_browser_native: %s FAIL -- %s has no usable rect to click (%p %.0fx%.0f).", verdict, what, w, sz.X, sz.Y);
        return false;
    }
    PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f);
    return true;
}

}  // namespace

bool RedBoxes() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_include_red);
    return s;
}

bool RedRows() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_dblclick_red);
    return s;
}

Move Run(int step, const Frame& f) {
    const uint64_t nowMs = f.nowMs;
    uint64_t& holdUntilMs = f.holdUntilMs;
    switch (step) {
        case kReopen:
            if (!ui::server_browser_native::IsOpen()) {
                if (!g_reopened) {
                    g_reopened = true;
                    ui::server_browser_native::Open();
                    holdUntilMs = nowMs + kSettleMs;
                }
                if (nowMs < holdUntilMs) return Hold();
                UE_LOGE("server_browser_native: INCLUDE FAIL -- the browser did not re-open for the include phases.");
                return Jump(kDblFind);   // the ladder ends on the DOUBLE CLICK JOIN verdict, whatever came before
            }
            holdUntilMs = nowMs + kAimSettleMs;   // the list repaints before the first box is read
            break;
        case kBoxAim1: {
            // The box to press: one whose class holds rows that no other box also leaves out, so its click must move the count.
            std::vector<Row> all;
            sm::CopyRows(all);
            bool found = false;
            for (const F::Include c : kBoxes) {
                const int before = Kept(all, c, false), after = Kept(all, c, true);
                if (before != after) { g_box = c; g_before = before; g_after = after; found = true; break; }
            }
            if (!found) {
                UE_LOGE("server_browser_native: INCLUDE SKIP -- none of the %zu listed servers belongs to a class only one box "
                        "decides, so whether a box changes the list is UNMEASURED -- not passing.", all.size());
                return Jump(kDblFind);
            }
            if (!AimAt(F::Box(g_box), "INCLUDE", "the include box")) return Jump(kDblFind);
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        }
        case kBoxAim2:
            if (!AimAt(F::Box(g_box), "INCLUDE", "the include box")) return Jump(kDblFind);
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        case kBoxDown1:
        case kBoxDown2:
        case kDblDown1:
            if (nowMs < holdUntilMs) return Hold();
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            holdUntilMs = nowMs + kClickGapMs;
            break;
        case kBoxUp1:
        case kBoxUp2:
        case kDblUp1:
        case kDblUp2:
            if (nowMs < holdUntilMs) return Hold();
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            holdUntilMs = nowMs + (step == kDblUp1 ? kClickGapMs : kSettleMs);
            break;
        case kDblDown2:
            if (nowMs < holdUntilMs) return Hold();
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            holdUntilMs = nowMs + kClickGapMs;
            break;
        case kBoxVerify1:
        case kBoxVerify2: {
            const bool second = step == kBoxVerify2;
            const int want = second ? g_before : g_after;
            const int got = rows::Matching();
            if (got != want && nowMs < holdUntilMs) return Hold();
            if (got != want) {
                UE_LOGE("server_browser_native: INCLUDE FAIL -- after %s click on the box the list matches %d server(s) "
                        "(expected %d). The box is not hit-testable, or its click is not bound, or the list ignores it.",
                        second ? "the second" : "the first", got, want);
                return Jump(kDblFind);
            }
            if (second)
                UE_LOGW("server_browser_native: INCLUDE PASS -- a click on an include box moved the list from %d to %d "
                        "server(s) and a second click restored it.", g_before, g_after);
            break;
        }
        case kDblFind: {
            g_dblIndex = -1;
            const int n = rows::ShownRows();
            for (int i = 0; i < n; ++i)
                if (rows::ShownAt(i).Full()) { g_dblIndex = i; g_dblId = rows::ShownAt(i).lobbyId; break; }
            if (g_dblIndex < 0) {
                UE_LOGE("server_browser_native: DOUBLE CLICK JOIN SKIP -- no full server is shown, and a join that is not "
                        "declined before the dial would leave the browser; whether a double click joins is UNMEASURED -- not "
                        "passing.");
                return End();
            }
            void* btn = ui::server_browser_table::Button(g_dblIndex);
            if (!btn || !U::ScrollWidgetIntoView(ui::server_browser_table::Panel(), btn, false)) {
                UE_LOGE("server_browser_native: DOUBLE CLICK JOIN FAIL -- the full server's row could not be scrolled into view.");
                return End();
            }
            holdUntilMs = nowMs + kAimSettleMs;   // the list lays the row out before it can be aimed at
            break;
        }
        case kDblAim: {
            if (nowMs < holdUntilMs) return Hold();
            void* btn = ui::server_browser_table::Button(g_dblIndex);
            if (!AimAt(btn, "DOUBLE CLICK JOIN", "the full server's row")) return End();
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        }
        case kDblVerify: {
            const char* out = ui::server_browser_actions::LastOutcome();
            const bool declined = out && std::strcmp(out, "connect:full") == 0;
            const bool picked = g_dblId == rows::SelectedId();
            if (!(declined && picked) && nowMs < holdUntilMs) return Hold();
            if (declined && picked)
                UE_LOGW("server_browser_native: DOUBLE CLICK JOIN PASS -- two quick presses on the full server's row picked it "
                        "and reached the join path with its lobby id (outcome '%s').", out);
            else
                UE_LOGE("server_browser_native: DOUBLE CLICK JOIN FAIL -- after two quick presses on a full server's row the "
                        "pick is %s and the join outcome reads '%s' (expected the row picked and 'connect:full'). The row "
                        "is not hit-testable, its click is not bound, or the second press is not read as a double click.",
                        picked ? "that row" : "not that row", out ? out : "(null)");
            return End();
        }
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::include
