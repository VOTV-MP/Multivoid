// ui/server_browser_selftest_table.cpp -- see ui/server_browser_selftest_table.h.

#include "ui/server_browser_selftest_table.h"

#include "ui/native_text_field.h"
#include "ui/server_browser_filter.h"   // what the include boxes leave out
#include "ui/server_browser_native.h"   // the search field the typing aims at
#include "ui/server_browser_panels.h"   // the status line the cut is said on
#include "ui/server_browser_rows.h"     // the model the verdicts read
#include "ui/server_browser_table.h"    // the header buttons and their arrows

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/lobby_client.h"
#include "coop/session/session_manager.h"   // CopyRows -- the fetched rows the expectation is counted on
#include "coop/dev/game_window.h"       // PostChar / PostKeyPress -- the keys the typing sends
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ui::server_browser_selftest::table {
namespace {

namespace U    = ue_wrap::umg;
namespace rows = ui::server_browser_rows;
namespace NTF  = ui::native_text_field;

constexpr uint64_t kSettleMs = 3000;   // how long a click or posted key may take to show in the model before the verdict is FAIL
constexpr uint64_t kAimSettleMs = 200;   // the game reads a cursor move on its own tick: a press waits this long after the aim
constexpr int      kMaxNeedle = 6;

std::vector<std::string> g_before;   // the names in the order they had before the first click
std::string g_needle;                // what the search phase types, lower case
int         g_total    = 0;          // the rows shown before the search
int         g_totalMatching = 0;     // what the list reported matching before the search, before its row cut

char Low(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

std::string Lower(const std::string& s) {
    std::string o = s;
    for (char& c : o) c = Low(c);
    return o;
}

std::vector<std::string> ShownNames() {
    std::vector<std::string> v;
    const int n = rows::ShownRows();
    for (int i = 0; i < n; ++i) v.push_back(Lower(rows::ShownAt(i).name));
    return v;
}

bool Ordered(const std::vector<std::string>& v, bool descending) {
    for (size_t i = 1; i < v.size(); ++i)
        if (descending ? v[i - 1] < v[i] : v[i - 1] > v[i]) return false;
    return true;
}

// Aims the pointer at the centre of `w`; false (with the FAIL said) when it has no rect to aim at.
bool Aim(void* w, const char* verdict, const char* what) {
    ue_wrap::FVector2D tl{}, sz{};
    if (!w || !U::WidgetScreenRect(w, tl, sz) || sz.X < 1.f || sz.Y < 1.f) {
        UE_LOGE("server_browser_native: %s FAIL -- %s has no usable rect to click (%p %.0fx%.0f).", verdict, what, w, sz.X, sz.Y);
        return false;
    }
    PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f);
    return true;
}

// How many of the shown rows hold `needle` in their lower-cased name.
int Containing(const std::string& needle) {
    int hits = 0;
    const int n = rows::ShownRows();
    for (int i = 0; i < n; ++i)
        if (Lower(rows::ShownAt(i).name).find(needle) != std::string::npos) ++hits;
    return hits;
}

// How many of ALL the listed servers the include boxes and the search leave in: the count the list reports before its row cut.
// Judged here from the fetched rows and the needle, never from the model it is checked against.
int ExpectedMatching(const std::string& needle) {
    std::vector<coop::net::lobby::LobbyRow> all;
    coop::session_manager::CopyRows(all);
    int hits = 0;
    for (const coop::net::lobby::LobbyRow& r : all)
        if (!ui::server_browser_filter::Leaves(r) && Lower(r.name).find(needle) != std::string::npos) ++hits;
    return hits;
}

// Whether the status line says the cut: both numbers of "Showing N of M" are in its text.
bool StatusSaysCut(int shown, int matching) {
    const std::string& line = ui::server_browser_panels::CountLine();
    return line.find(std::to_string(shown)) != std::string::npos && line.find(std::to_string(matching)) != std::string::npos;
}

// Whether the master listed more than the client keeps (its 512 cut fired): then the status must say how many it kept.
bool ClientCutFired() { return coop::session_manager::RowsListed() > static_cast<size_t>(rows::Count()); }
bool StatusSaysClientCut() {
    return ui::server_browser_panels::CountLine().find(ui::server_browser_panels::ClientCutNote(rows::Count())) != std::string::npos;
}

// A needle that narrows: a short prefix of one shown name that some rows hold and some do not. Letters and digits only, so the
// keystrokes are plain characters.
bool PickNeedle() {
    const int n = rows::ShownRows();
    for (int i = 0; i < n; ++i) {
        const std::string name = Lower(rows::ShownAt(i).name);
        for (int len = 1; len <= kMaxNeedle && len <= static_cast<int>(name.size()); ++len) {
            const char c = name[static_cast<size_t>(len - 1)];
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) break;
            const std::string needle = name.substr(0, static_cast<size_t>(len));
            const int hits = Containing(needle);
            if (hits > 0 && hits < n) {
                g_needle = needle;
                g_totalMatching = rows::Matching();
                g_total = n;
                return true;
            }
        }
    }
    return false;
}

}  // namespace

bool Red() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_table_red);
    return s;
}

bool SearchRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_search_red);
    return s;
}

Move Run(int step, const Frame& f) {
    const uint64_t nowMs = f.nowMs;
    uint64_t& holdUntilMs = f.holdUntilMs;
    namespace TB = ui::server_browser_table;
    switch (step) {
        case kSortRead: {
            g_before = ShownNames();
            bool differ = false;
            for (size_t i = 1; i < g_before.size(); ++i) differ = differ || g_before[i] != g_before[0];
            if (g_before.size() < 3 || !differ) {
                UE_LOGE("server_browser_native: TABLE SORT SKIP -- the list holds %zu row(s) %s; a sort needs three that "
                        "differ, so whether a header click sorts is UNMEASURED -- not passing.", g_before.size(),
                        differ ? "" : "of one name");
                return Jump(kFindAim);
            }
            break;
        }
        case kSortAim1:
        case kSortAim2:
            if (!Aim(TB::ServerHeader(), "TABLE SORT", "the Server header")) return Jump(kFindAim);
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        case kSortDown1:
        case kSortDown2:
        case kFindDown:
            // The game reads the cursor's move on its own tick: the press waits out the settle the aim set.
            if (nowMs < holdUntilMs) return Hold();
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        case kSortUp1:
        case kSortUp2:
        case kFindUp:
            if (nowMs < holdUntilMs) return Hold();
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            holdUntilMs = nowMs + kSettleMs;
            break;
        case kSortVerify1:
        case kSortVerify2: {
            const bool second = step == kSortVerify2;
            const std::vector<std::string> now = ShownNames();
            const bool ordered = Ordered(now, second);
            const bool arrow = TB::ServerArrow() == (second ? 2 : 1);
            if (!(ordered && arrow) && nowMs < holdUntilMs) return Hold();
            if (!(ordered && arrow)) {
                UE_LOGE("server_browser_native: TABLE SORT FAIL -- after %s click on the Server header the rows are %s "
                        "(expected %s) and the arrow reads %d (expected %d). The header is not hit-testable, or its click "
                        "is not bound, or the sort did not reach the rows.", second ? "the second" : "the first",
                        ordered ? "in the right order" : "not in order", second ? "descending" : "ascending",
                        TB::ServerArrow(), second ? 2 : 1);
                return Jump(kFindAim);
            }
            if (second)
                UE_LOGW("server_browser_native: TABLE SORT PASS -- a click on the Server header ordered the %zu rows "
                        "ascending with the up arrow, and a second click reversed them with the down arrow.", now.size());
            break;
        }
        case kFindAim: {
            NTF::Field* field = ui::server_browser_native::SearchField();
            if (!field || !Aim(NTF::Box(field), "SEARCH", "the search box")) return Jump(kTableDone);
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        }
        case kFindType: {
            NTF::Field* field = ui::server_browser_native::SearchField();
            if (field && !NTF::Focused(field) && nowMs < holdUntilMs) return Hold();
            if (!field || !NTF::Focused(field)) {
                UE_LOGE("server_browser_native: SEARCH FAIL -- a click on the search box did not give it the keyboard, so "
                        "typed characters have nowhere to go.");
                return Jump(kTableDone);
            }
            if (!PickNeedle()) {
                UE_LOGE("server_browser_native: SEARCH SKIP -- no short prefix of a shown name narrows the %d rows, so "
                        "whether typing narrows them is UNMEASURED -- not passing.", rows::ShownRows());
                return Jump(kTableDone);
            }
            for (const char c : g_needle) {
                if (!coop::dev::game_window::PostChar(static_cast<wchar_t>(c))) {
                    UE_LOGE("server_browser_native: SEARCH FAIL -- there is no game window to post the keys to.");
                    return Jump(kTableDone);
                }
            }
            holdUntilMs = nowMs + kSettleMs;
            break;
        }
        case kFindVerify: {
            // The cut holds the table at kMaxRows, so the count that narrows is the list's own (Matching, before the cut),
            // judged against the fetched rows; the table shows the best of them, and the status line says so when it cut.
            const bool typed = rows::Search() == g_needle;
            const int shown = rows::ShownRows();
            const int matching = rows::Matching();
            const int want = ExpectedMatching(g_needle);
            const int wantShown = want < rows::kMaxRows ? want : rows::kMaxRows;
            const bool cut = matching > shown;
            const bool clientCut = ClientCutFired();
            const bool narrowed = typed && matching == want && matching < g_totalMatching && shown == wantShown &&
                                  Containing(g_needle) == shown && (!cut || StatusSaysCut(shown, matching)) &&
                                  (!clientCut || StatusSaysClientCut());
            if (!narrowed && nowMs < holdUntilMs) return Hold();
            if (!narrowed) {
                UE_LOGE("server_browser_native: SEARCH FAIL -- after typing '%s' the list's search reads '%s', %d server(s) "
                        "match (expected %d, from %d before) and the table shows %d (expected %d); status line says '%s'. The "
                        "box does not tell the list about a change, or the list does not narrow by it, or the status does not "
                        "say the cut, or does not say the client kept only part of the master's list.", g_needle.c_str(), rows::Search().c_str(), matching, want, g_totalMatching, shown,
                        wantShown, ui::server_browser_panels::CountLine().c_str());
                return Jump(kTableDone);
            }
            UE_LOGW("server_browser_native: SEARCH PASS -- typing '%s' narrowed the list from %d to %d match(es), %d shown, each "
                    "holding it in its name%s; status line: \"%s\".", g_needle.c_str(), g_totalMatching, matching, shown,
                    cut ? ", and the status line says the cut" : "", ui::server_browser_panels::CountLine().c_str());
            break;
        }
        case kFindBack:
            for (size_t i = 0; i < g_needle.size(); ++i) {
                if (!coop::dev::game_window::PostKeyPress(VK_BACK)) {
                    UE_LOGE("server_browser_native: SEARCH CLEAR FAIL -- there is no game window to post the Backspaces to.");
                    return Jump(kTableDone);
                }
            }
            holdUntilMs = nowMs + kSettleMs;
            break;
        case kFindRestore: {
            const bool cleared = rows::Search().empty() && rows::ShownRows() == g_total && rows::Matching() == g_totalMatching;
            if (!cleared && nowMs < holdUntilMs) return Hold();
            if (cleared)
                UE_LOGW("server_browser_native: SEARCH CLEAR PASS -- the Backspaces emptied the search and the list is back "
                        "to its %d rows.", g_total);
            else
                UE_LOGE("server_browser_native: SEARCH CLEAR FAIL -- after %zu Backspaces the search reads '%s' and the list "
                        "shows %d row(s) (expected empty and %d).", g_needle.size(), rows::Search().c_str(), rows::ShownRows(),
                        g_total);
            break;
        }
        case kTableDone:
            // The keyboard goes back to the game: a focused box would take the Escape the phases below press.
            if (NTF::Field* field = ui::server_browser_native::SearchField()) NTF::Blur(field);
            break;
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::table
