// ui/server_browser_selftest_pane.cpp -- see ui/server_browser_selftest_pane.h.

#include "ui/server_browser_selftest_pane.h"

#include "ui/server_browser_pane.h"

#include "coop/net/lobby_detail.h"
#include "ui/mod_settings/mod_settings_calls.h"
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
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::pane
