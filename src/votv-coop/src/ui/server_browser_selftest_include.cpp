// ui/server_browser_selftest_include.cpp -- see ui/server_browser_selftest_include.h.

#include "ui/server_browser_selftest_include.h"

#include "ui/server_browser_actions.h"   // LastOutcome -- what the double click decided
#include "ui/server_browser_filter.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_rows.h"
#include "ui/server_browser_table.h"

#include "coop/dev/posted_click.h"       // LostClick -- the trace of a click with no effect
#include "coop/net/lobby_client.h"
#include "coop/session/session_manager.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace ui::server_browser_selftest::include {
namespace {

namespace rows = ui::server_browser_rows;
namespace F   = ui::server_browser_filter;
namespace sm  = coop::session_manager;
namespace PC  = coop::dev::posted_click;
using Row = coop::net::lobby::LobbyRow;

constexpr F::Include kBoxes[] = {F::Include::Locked, F::Include::Full, F::Include::NoGuests, F::Include::OtherVersions,
                                 F::Include::Cheats};

F::Include g_box        = F::Include::Locked;
int        g_before     = 0;   // the rows the list matches before the first click
int        g_after      = 0;   // ...and what they must be after it
std::string g_dblId;           // the full server's lobby id the double click aims at
int         g_dblIndex  = -1;
uint64_t    g_dblFirstMs = 0;  // when the double click's first release was posted
bool        g_reopened  = false;

bool InClass(const Row& r, F::Include c) {
    switch (c) {
    case F::Include::NoGuests: return r.playersCur <= 1;
    case F::Include::Full: return r.Full();
    case F::Include::Locked: return r.locked;
    case F::Include::Cheats: return r.cheats == 1;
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

// The box to press: one whose class holds rows that no other box also leaves out, so its click must move the count.
bool PickBox() {
    std::vector<Row> all;
    sm::CopyRows(all);
    for (const F::Include c : kBoxes) {
        const int before = Kept(all, c, false), after = Kept(all, c, true);
        if (before != after) { g_box = c; g_before = before; g_after = after; return true; }
    }
    UE_LOGE("server_browser_native: INCLUDE SKIP -- none of the %zu listed servers belongs to a class only one box "
            "decides, so whether a box changes the list is UNMEASURED -- not passing.", all.size());
    return false;
}

// The filter itself asked about a row that says cheats on, off and nothing: with the box off only "on" is left out, with it on
// none is. The box is pressed through its own Toggle and pressed back.
bool CheatsBoxLeavesRight() {
    Row r;
    r.playersCur = 2;
    r.playersMax = 4;
    r.cheats = -1;
    if (F::Leaves(r)) {
        UE_LOGE("server_browser_native: INCLUDE INVALID -- another include box leaves out the row the cheats check stands on, so "
                "what the cheats box leaves out is UNMEASURED -- not passing.");
        return false;
    }
    bool right = true;
    for (int pass = 0; pass < 2; ++pass) {
        const bool included = F::Includes(F::Include::Cheats);
        for (const int cheats : {1, 0, -1}) {
            r.cheats = cheats;
            const bool want = cheats == 1 && !included;
            if (F::Leaves(r) == want) continue;
            right = false;
            UE_LOGE("server_browser_native: INCLUDE FAIL -- with the cheats box %s, a row with cheats %d is %s.",
                    included ? "on" : "off", cheats, want ? "kept" : "left out");
        }
        F::Toggle(F::Box(F::Include::Cheats));
    }
    if (right)
        UE_LOGW("server_browser_native: INCLUDE CHEATS PASS -- the box off leaves out a row with cheats on and no other.");
    return right;
}

}  // namespace

Move Run(int step, const Frame& f) {
    const uint64_t nowMs = f.nowMs;
    uint64_t& holdUntilMs = f.holdUntilMs;
    switch (step) {
        case kReopen: {
            if (!g_reopened) {
                g_reopened = true;
                if (!ui::server_browser_native::IsOpen()) ui::server_browser_native::Open();
                holdUntilMs = nowMs + kWaitMs;
            }
            const bool open = ui::server_browser_native::IsOpen();
            const bool laid = open && Usable(F::Box(F::Include::Locked));
            if (!laid && nowMs < holdUntilMs) return Hold();
            g_reopened = false;   // the wait is over: the next run of the self-check opens and waits anew
            if (!laid) {
                UE_LOGE("server_browser_native: INCLUDE INVALID -- %s within the wait, so what a box does is UNMEASURED "
                        "-- not passing.", open ? "the include boxes were not laid out" : "the browser did not re-open");
                return Jump(kDblFind);   // the ladder ends on the DOUBLE CLICK JOIN verdict, whatever came before
            }
            if (!CheatsBoxLeavesRight() || !PickBox()) return Jump(kDblFind);
            break;
        }
        case kBoxClick1:
        case kBoxClick2: {
            void* const box = F::Box(g_box);
            switch (ClickStep(box, "INCLUDE", "the include box")) {
                case Click::Waiting: return Hold();
                case Click::Done: break;
                case Click::NoRect:
                    UE_LOGE("server_browser_native: INCLUDE FAIL -- the include box has no usable rect to click (%p).", box);
                    return Jump(kDblFind);
                case Click::Invalid: return Jump(kDblFind);
            }
            break;
        }
        case kBoxVerify1:
        case kBoxVerify2: {
            const bool second = step == kBoxVerify2;
            const int want = second ? g_before : g_after;
            const int got = rows::Matching();
            if (got != want) {
                PC::LostClick();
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
            if (!ui::server_browser_table::RowList().ScrollToRank(g_dblIndex)) {
                UE_LOGE("server_browser_native: DOUBLE CLICK JOIN FAIL -- the full server's row could not be scrolled into view.");
                return End();
            }
            holdUntilMs = nowMs + kWaitMs;
            break;
        }
        case kDblLaid:
            // The list lays the scrolled-to row out before it can be clicked.
            if (Usable(ui::server_browser_table::RowList().ButtonOfRank(g_dblIndex))) break;
            if (nowMs < holdUntilMs) return Hold();
            UE_LOGE("server_browser_native: DOUBLE CLICK JOIN INVALID -- the full server's row was not laid out within the "
                    "wait, so whether a double click joins is UNMEASURED -- not passing.");
            return End();
        case kDblClick1:
        case kDblClick2: {
            void* const btn = ui::server_browser_table::RowList().ButtonOfRank(g_dblIndex);
            switch (ClickStep(btn, "DOUBLE CLICK JOIN", "the full server's row")) {
                case Click::Waiting: return Hold();
                case Click::Done: break;
                case Click::NoRect:
                    UE_LOGE("server_browser_native: DOUBLE CLICK JOIN FAIL -- the full server's row has no usable rect to "
                            "click (%p).", btn);
                    return End();
                case Click::Invalid: return End();
            }
            if (step == kDblClick1) g_dblFirstMs = LastReleaseMs();
            break;
        }
        case kDblVerify: {
            const char* out = ui::server_browser_actions::LastOutcome();
            const bool declined = out && std::strcmp(out, "connect:full") == 0;
            const bool picked = g_dblId == rows::SelectedId();
            const uint64_t gapMs = LastReleaseMs() - g_dblFirstMs;
            if (declined && picked) {
                UE_LOGW("server_browser_native: DOUBLE CLICK JOIN PASS -- two quick presses on the full server's row picked it "
                        "and reached the join path with its lobby id (outcome '%s').", out);
            } else if (gapMs > ::GetDoubleClickTime()) {
                UE_LOGE("server_browser_native: DOUBLE CLICK JOIN INVALID -- the two posted clicks were %llu ms apart, more "
                        "than the system's double-click time, so they are not a double click -- not passing.",
                        static_cast<unsigned long long>(gapMs));
            } else {
                PC::LostClick();
                UE_LOGE("server_browser_native: DOUBLE CLICK JOIN FAIL -- after two quick presses on a full server's row the "
                        "pick is %s and the join outcome reads '%s' (expected the row picked and 'connect:full'). The row "
                        "is not hit-testable, its click is not bound, or the second press is not read as a double click.",
                        picked ? "that row" : "not that row", out ? out : "(null)");
            }
            return End();
        }
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::include
