// ui/server_browser_selftest_pane.cpp -- see ui/server_browser_selftest_pane.h.

#include "ui/server_browser_selftest_pane.h"

#include "ui/server_browser_pane.h"

#include "coop/net/lobby_detail.h"
#include "coop/net/master_slots.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/server_browser_actions.h"
#include "ui/server_browser_panels.h"
#include "ui/server_browser_rows.h"
#include "ui/server_browser_table.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace ui::server_browser_selftest::pane {
namespace {

namespace U  = ue_wrap::umg;
namespace SP = ui::server_browser_pane;
namespace LD = coop::net::lobby_detail;
namespace calls = ui::mod_settings::calls;
namespace RW = ui::server_browser_rows;
namespace TB = ui::server_browser_table;
namespace panels = ui::server_browser_panels;

// The lobby the two pane shots are about; empty before the pick and after a SKIP.
std::string g_shotId;

constexpr uint64_t kDetailWaitMs = 10000;   // how long the master's answer may take to be drawn before the shot is INVALID
constexpr uint64_t kSettleMs    = 3000;   // how long the click may take to show before the verdict is FAIL
constexpr uint64_t kAimSettleMs = 200;    // the game reads a cursor move on its own tick: the press waits this long

bool Visible(void* w) {
    const auto v = U::WidgetVisibility(w);
    return v.has_value() && *v == 0;   // ESlateVisibility::Visible
}

// What the text block says now, through its own GetText; false when the read itself failed.
bool Read(void* w, std::wstring& out) { return w && calls::GetText(w, L"TextBlock", L"GetText", out); }

// Judges one drawn row against what a made detail says: whether it is shown, its nick and time exactly, and whether its mark
// holds a word. The mark's word is the interface language's, so only its presence is judged.
bool RowSays(int i, bool shown, const wchar_t* nick, const wchar_t* time, bool hostMark, std::string& why) {
    SP::PlayerWidgets w;
    if (!SP::PlayerAt(i, w)) { why = "row " + std::to_string(i) + " is not in the pool"; return false; }
    if (Visible(w.row) != shown) { why = "row " + std::to_string(i) + (shown ? " is hidden" : " is shown"); return false; }
    if (!shown) return true;
    std::wstring n, t, m;
    if (!Read(w.nick, n) || !Read(w.time, t) || !Read(w.mark, m)) { why = "row " + std::to_string(i) + " could not be read"; return false; }
    if (n != nick || t != time || m.empty() == hostMark) {
        why = "row " + std::to_string(i) + " reads '" + calls::Narrow(n) + "' '" + calls::Narrow(t) + "' '" + calls::Narrow(m) + "'";
        return false;
    }
    return true;
}

// A line that stands where it should: shown, and saying something.
bool LineSays(void* line, std::string& why, const char* what) {
    std::wstring text;
    if (!Read(line, text) || !Visible(line) || text.empty()) { why = std::string(what) + " is not drawn"; return false; }
    return true;
}

// The pane's Players section drawn from a made detail: three players, the host nameless, then the same lobby with its names
// kept private. A row is judged by what its text blocks read back, not by what the pane meant to write.
void CheckPlayers() {
    LD::Detail d;
    d.state = LD::State::Ready;
    d.namesKnown = true;
    d.players = {{std::string(), 5400, true}, {"Ghezra", 3725, false}, {"Pel", 59, false}};
    SP::ShowPlayers(d, "Test Lobby");
    std::string why;
    bool ok = RowSays(0, true, L"Test Lobby", L"1:30", true, why) && RowSays(1, true, L"Ghezra", L"1:02", false, why) &&
              RowSays(2, true, L"Pel", L"0:00", false, why) && RowSays(3, false, nullptr, nullptr, false, why) &&
              LineSays(SP::PlayersFootnote(), why, "the footnote under the rows");
    if (ok) {
        d.namesHidden = true;
        SP::ShowPlayers(d, "Test Lobby");
        ok = RowSays(0, false, nullptr, nullptr, false, why) && RowSays(1, false, nullptr, nullptr, false, why) &&
             LineSays(SP::PlayersNoteLine(), why, "the hidden-names line");
        if (ok && Visible(SP::PlayersFootnote())) {
            ok = false;
            why = "the footnote shows over hidden names";
        }
    }
    if (ok)
        UE_LOGW("server_browser_native: PLAYERS PASS -- a made detail drew three rows (the nameless host as the lobby's name "
                "and 'host', 3725 s as 1:02) and hidden names drew the hidden line and no row.");
    else
        UE_LOGE("server_browser_native: PLAYERS FAIL -- %s.", why.c_str());
}

// Picks the first unlocked row at or after `from`, as a click does, and opens Players over it. False when there is none.
bool PickUnlockedFrom(int from) {
    int at = -1;
    for (int i = from; i < RW::ShownRows() && at < 0; ++i)
        if (!RW::ShownAt(i).locked) at = i;
    if (at < 0) return false;
    g_shotId = RW::RowId(at);
    RW::Choose(g_shotId);
    TB::RepaintPick();
    TB::ScrollPickIntoView();
    SP::OnHeaderClicked(SP::PlayersHeader());   // Players is the open section, whatever the fold phase left
    SP::Sync();
    panels::Sync(true);
    ui::server_browser_actions::SyncEnabled();
    return true;
}

}  // namespace

Move Run(int step, const Frame& f) {
    const uint64_t nowMs = f.nowMs;
    uint64_t& holdUntilMs = f.holdUntilMs;
    switch (step) {
        case kFoldAim: {
            CheckPlayers();   // its own verdict, said before the fold click's and not skipped by a FAIL of that one
            ue_wrap::FVector2D tl{}, sz{};
            void* h = SP::MoreInfoHeader();
            if (!h || !U::WidgetScreenRect(h, tl, sz) || sz.X < 1.f || sz.Y < 1.f) {
                UE_LOGE("server_browser_native: MORE INFO FAIL -- the More info header has no usable rect to click (%p %.0fx%.0f).",
                        h, sz.X, sz.Y);
                return Jump(kFoldAfter);
            }
            if (SP::Open() != SP::Section::Players) {
                UE_LOGE("server_browser_native: MORE INFO FAIL -- the pane did not start with Players open.");
                return Jump(kFoldAfter);
            }
            PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f);
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        }
        case kFoldDown:
            if (nowMs < holdUntilMs) return Hold();
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        case kFoldUp:
            if (nowMs < holdUntilMs) return Hold();
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            holdUntilMs = nowMs + kSettleMs;
            break;
        case kFoldVerify: {
            const bool folded = SP::Open() == SP::Section::MoreInfo && Visible(SP::MoreInfoBody()) && !Visible(SP::PlayersBody());
            if (!folded && nowMs < holdUntilMs) return Hold();
            if (folded)
                UE_LOGW("server_browser_native: MORE INFO PASS -- a click on the More info header opened that section and "
                        "folded Players.");
            else
                UE_LOGE("server_browser_native: MORE INFO FAIL -- after a click on the More info header the open section reads "
                        "%s, More info is %s and Players is %s (expected More info open, Visible, and Players hidden).",
                        SP::Open() == SP::Section::MoreInfo ? "More info" : "Players",
                        Visible(SP::MoreInfoBody()) ? "Visible" : "hidden", Visible(SP::PlayersBody()) ? "Visible" : "hidden");
            // A FAIL is said and the ladder goes on to the next family, as every red arm does.
            break;
        }
        case kShotPick: {
            // The pick a click makes (the keys' path: the model's Choose, then every repaint OnRowClicked runs), on the first
            // row that is not locked: the fake master answers an unlocked lobby's detail with its players, bar one lobby that
            // answers hidden names (the next phase moves on from it).
            g_shotId.clear();
            if (!PickUnlockedFrom(0)) {
                UE_LOGE("server_browser_native: PANE SHOT SKIP -- the list shows %d row(s) and none is unlocked, so the pane "
                        "over a real picked row is UNMEASURED -- not passing.", RW::ShownRows());
                return Jump(kShotAfter);
            }
            holdUntilMs = nowMs + kDetailWaitMs;   // the bound on the wait below, which can only say INVALID
            break;
        }
        case kShotPlayers: {
            // The wait is on the detail itself: Ready is the master's answer, and the rows are read back as drawn. Nothing here
            // repaints the pane: it repaints on the menu tick that sees the answer land, which is the path measured. A terminal
            // answer that is not a detail is said at once.
            const std::string master = coop::net::master_slots::Selected().url;
            const LD::Detail d = LD::CopyDetail(master, g_shotId);
            if (d.state == LD::State::Ready && d.namesHidden) {
                // The lobby that keeps its names private has no rows to shoot: the next unlocked row is the one to show.
                int at = 0;
                while (at < RW::ShownRows() && RW::RowId(at) != g_shotId) ++at;
                if (PickUnlockedFrom(at + 1)) {
                    holdUntilMs = nowMs + kDetailWaitMs;
                    return Hold();
                }
                UE_LOGE("server_browser_native: PANE SHOT SKIP -- every unlocked row answers hidden names, so the pane over a "
                        "real picked row with players is UNMEASURED -- not passing.");
                return Jump(kShotAfter);
            }
            // Terminal: an answer that is not a detail, or one with no player rows to draw (nobody listed).
            const bool terminal = d.state == LD::State::Gone || d.state == LD::State::OldMaster ||
                                  d.state == LD::State::TooMany || d.state == LD::State::Failed ||
                                  (d.state == LD::State::Ready && d.players.empty());
            SP::PlayerWidgets w;
            const bool drawn = d.state == LD::State::Ready && SP::PlayerAt(0, w) && Visible(w.row) &&
                               SP::Open() == SP::Section::Players && Visible(SP::PlayersBody());
            if (!drawn && !terminal && nowMs < holdUntilMs) return Hold();   // WAITING: the answer or its repaint
            if (!drawn) {
                UE_LOGE("server_browser_native: PANE SHOT INVALID -- lobby '%s' detail state %d (waited up to %llu ms): the pane "
                        "never drew a real detail, so no frame holds what the shot describes -- not passing.",
                        g_shotId.c_str(), static_cast<int>(d.state), static_cast<unsigned long long>(kDetailWaitMs));
                return Jump(kShotAfter);
            }
            UE_LOGW("server_browser_native: PANE SHOT PLAYERS -- the pane shows picked lobby '%s' (unlocked) with Players open and "
                    "%d player(s) in its detail: the About lines over the Players rows, the host's row first and marked, then the "
                    "footnote.", g_shotId.c_str(), static_cast<int>(d.players.size()));
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kShotMore:
            if (nowMs < holdUntilMs) return Hold();   // HOLDING: give the capture poll a window
            SP::OnHeaderClicked(SP::MoreInfoHeader());
            if (SP::Open() != SP::Section::MoreInfo || !Visible(SP::MoreInfoBody()) || Visible(SP::PlayersBody())) {
                UE_LOGE("server_browser_native: PANE SHOT INVALID -- More info did not open over the picked lobby '%s', so the "
                        "frame is not the one the shot describes -- not passing.", g_shotId.c_str());
                return Jump(kShotAfter);
            }
            UE_LOGW("server_browser_native: PANE SHOT MORE -- the pane shows picked lobby '%s' with More info open: Connection, "
                    "Already in, Game, Multivoid, World, Mode, Custom content, Host key, Listed.", g_shotId.c_str());
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        case kShotMoreHold:
            if (nowMs < holdUntilMs) return Hold();   // HOLDING
            SP::OnHeaderClicked(SP::PlayersHeader());   // the pane is left on the section it opens on
            break;
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::pane
