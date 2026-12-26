// coop/dev/hs_drill_rows.cpp -- the leg of the host walk that answers the window's two drop-downs (see coop/dev/hs_drill.h and
// hs_drill_detail.h, the row hs_drill_rows), in place of the window's key steps. By posted clicks through each list it picks the
// player limit 8 and the other connection type and judges that the window follows and nothing is written; Back, open again: the
// stored answers are shown; picked again, the walk presses Host, and the host walk's verdict reads what was written and what
// the session started with (RowsHostHolds).
//
// A list is a Slate menu whose rows are no widgets of ours, so the pointer is walked down it a few units a press until the
// drop-down reads the option wanted: no row height is assumed. Every FAIL is read at its event, the click handled and the window
// read after it; a wait past its bound ends INVALID, never FAIL. Between the two rounds a list is opened twice more: Escape must
// take only the list down, and Enter must be the list's, neither closing the window nor hosting. The walk's end puts the stored
// answers back (RowsPutBack).

#include "hs_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/setting_words.h"
#include "coop/dev/game_window.h"
#include "coop/dev/hs_drill.h"
#include "coop/dev/posted_click.h"
#include "coop/net/player_limit.h"
#include "coop/session/host_code.h"
#include "coop/session/host_intent.h"
#include "coop/session/host_start.h"
#include "coop/text/utf8_codec.h"
#include "ui/host_session_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_keys.h"
#include "ui/native_screen_rows.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::hs_drill {

bool ComboDeaf() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::hs_drill_rows) == "combodeaf";
    return s;
}

bool ListKeysOff() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::hs_drill_rows) == "keysdeaf";
    return s;
}

namespace detail {
namespace {

namespace PC  = coop::dev::posted_click;
namespace HSS = ui::host_session_settings;
namespace NR  = ui::native_screen_rows;
namespace U   = ue_wrap::umg;
namespace NK  = ui::native_keys;
namespace GW  = coop::dev::game_window;
namespace GT  = ue_wrap::game_thread;
namespace cfg = coop::config;

constexpr int   kBoundTicks = 600;      // a wait on a widget, a click or a list, in ticks; past it the drill is INVALID
constexpr float kFirstPx = 4.f;         // the first press on an open list, below the drop-down's bottom edge
constexpr float kStepPx = 6.f;          // and each next one this much lower: less than a row's height
constexpr int   kMaxProbes = 24;        // presses on one list before the drill gives up
constexpr const char* kLimit = "8";     // the player limit the leg picks

enum class Phase { Stored, Limit, Type, EscapeOnList, EnterOnList, Back, Closing, Reopened, LimitAgain, TypeAgain, Done };
enum class Sub { Aim, Held, WaitOpen, AimRow, HeldRow, Handled, WaitKey };

struct State {
    Phase       phase = Phase::Stored;
    Sub         sub = Sub::Aim;
    PC::Aim     aim;
    int         ticks = 0;
    int         probes = 0;
    float       off = kFirstPx;
    float       reach = 0.f;         // the open drop-down's own height, read at each press on its list
    std::string limit0;              // the stored player limit and connection type the run began with
    std::string hosting0;
    uint32_t    keysBefore = 0;      // ui/native_keys' counts of Escape and Enter, and of the Enters let through, at the post
    uint32_t    passedBefore = 0;
    unsigned    armedBefore = 0;     // the host intent's armed tally then
    bool        keySeen = false;     // the window procedure has handed the posted key over
    uint64_t    seenSerial = 0;      // the game thread's drain count at that moment
} g;

WindowVerdict Say(WindowEnd end, const char* fmt, ...) {
    char reason[300];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(reason, sizeof(reason), fmt, args);
    va_end(args);
    WindowVerdict v;
    v.end = end;
    v.reason = reason;
    return v;
}

bool Direct0() { return g.hosting0 == "direct"; }

std::string StoredLimit() { return cfg::ResolveEnum(::coop::config_registry::rows::net_max_players); }
std::string StoredHosting() { return cfg::ResolveEnum(::coop::config_registry::rows::net_lobby_hosting); }

int LimitCount() {
    std::vector<cfg::setting_words::Choice> choices;
    cfg::setting_words::Choices(::coop::config_registry::rows::net_max_players.row, StoredLimit(), choices);
    return static_cast<int>(choices.size());
}

// The index of a player limit in the drop-down's options, -1 when it is none of them.
int LimitIndex(const std::string& token) {
    std::vector<cfg::setting_words::Choice> choices;
    cfg::setting_words::Choices(::coop::config_registry::rows::net_max_players.row, token, choices);
    for (size_t i = 0; i < choices.size(); ++i)
        if (choices[i].token == token) return static_cast<int>(i);
    return -1;
}

void Next(Phase p) {
    g.phase = p;
    g.sub = Sub::Aim;
    g.ticks = 0;
    g.probes = 0;
    g.off = kFirstPx;
    PC::Forget(g.aim);
}

WindowVerdict Waited(const char* what) {
    if (++g.ticks < kBoundTicks) return {};
    return Say(WindowEnd::Invalid, "%s", what);
}

// Walks the pointer onto `w` and presses it. `released` once the button-up is posted.
WindowVerdict Press(void* w, const char* what, Sub held, bool& released) {
    released = false;
    if (!w) return Waited("a widget of the window never resolved");
    if (g.sub == held) {
        switch (PC::AwaitPress(g.aim, w, what)) {
            case PC::Landing::Wait:   return {};
            case PC::Landing::GaveUp: return Say(WindowEnd::Invalid, "%s: %s", what, PC::kNeverPressedText);
            case PC::Landing::Lost:   g.sub = Sub::Aim; return {};
            case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g.aim)) return Say(WindowEnd::Invalid, "the game window was not found to post to");
        released = true;
        return {};
    }
    switch (PC::AimAtWidget(g.aim, w)) {
        case PC::Aimed::NoWindow: return Say(WindowEnd::Invalid, "the game window was not found to post to");
        case PC::Aimed::Covered:  return Say(WindowEnd::Invalid, "%s: %s", what, PC::kCoveredText);
        case PC::Aimed::Wait:     return Waited("the pointer never reached a widget of the window");
        case PC::Aimed::On:       break;
    }
    switch (PC::PostDown(g.aim, w)) {
        case PC::Pressed::Sent:     g.sub = held; g.ticks = 0; return {};
        case PC::Pressed::Moved:    return Waited("a widget of the window never stood still");
        case PC::Pressed::NoWindow: return Say(WindowEnd::Invalid, "the game window was not found to post to");
    }
    return {};
}

// Picks option `want` of the drop-down, which lists `count`, by posted clicks: open the list, press down it until the drop-down
// reads `want`; `picked` once it does and the list is shut. The presses stay within the list's reach, its rows taken as no higher
// than the drop-down itself, with one row to spare: a press far below would land on the window's own buttons.
WindowVerdict Pick(void* combo, int want, int count, const char* what, bool& picked) {
    picked = false;
    if (!combo) return Waited("a drop-down of the window never resolved");
    if (g.sub == Sub::Aim || g.sub == Sub::Held) {
        if (g.sub == Sub::Aim && NR::ComboOpen(combo)) {
            g.sub = Sub::AimRow;
            PC::Forget(g.aim);
            return {};
        }
        bool released = false;
        const WindowVerdict v = Press(combo, what, Sub::Held, released);
        if (released) {
            g.sub = Sub::WaitOpen;
            g.ticks = 0;
        }
        return v;
    }
    switch (g.sub) {
        case Sub::WaitOpen:
            if (!NR::ComboOpen(combo)) return Waited("the drop-down's list never opened");
            g.sub = Sub::AimRow;
            g.ticks = 0;
            PC::Forget(g.aim);
            return {};
        case Sub::AimRow: {
            ue_wrap::FVector2D at{}, size{};
            if (!U::WidgetScreenRect(combo, at, size)) return Waited("the drop-down's place could not be read");
            g.reach = size.Y;
            switch (PC::AimAtPoint(g.aim, at.X + size.X * 0.5f, at.Y + size.Y + g.off)) {
                case PC::Aimed::NoWindow: return Say(WindowEnd::Invalid, "the game window was not found to post to");
                case PC::Aimed::On:       break;
                default:                  return Waited("the pointer never reached the drop-down's list");
            }
            const PC::Pressed pressed = PC::PostDown(g.aim, nullptr);
            if (pressed == PC::Pressed::NoWindow) return Say(WindowEnd::Invalid, "the game window was not found to post to");
            if (pressed == PC::Pressed::Sent) {
                g.sub = Sub::HeldRow;
                g.ticks = 0;
            }
            return {};
        }
        case Sub::HeldRow:
            if (!PC::PostUp(g.aim)) return Say(WindowEnd::Invalid, "the game window was not found to post to");
            g.sub = Sub::Handled;
            g.ticks = 0;
            return {};
        case Sub::Handled:
            if (!PC::ClickHandled(g.aim)) return Waited("a press on the drop-down's list was never handled");
            if (!NR::ComboOpen(combo) && NR::ComboChoice(combo) == want) {
                picked = true;
                return {};
            }
            if (++g.probes >= kMaxProbes || g.off + kStepPx > g.reach * static_cast<float>(count + 1))
                return Say(WindowEnd::Invalid, "%s: no press on the list chose option %d (it reads %d)", what, want,
                           NR::ComboChoice(combo));
            g.off += kStepPx;
            g.ticks = 0;
            g.sub = NR::ComboOpen(combo) ? Sub::AimRow : Sub::Aim;
            PC::Forget(g.aim);
            return {};
        default: return {};
    }
}

// The settings must still hold what the run began with: a pick changes only the window.
WindowVerdict ConfigUntouched(const char* when) {
    if (StoredLimit() != g.limit0 || StoredHosting() != g.hosting0)
        return Say(WindowEnd::Fail, "%s the settings hold limit %s and %s, not the %s and %s they began with", when,
                   StoredLimit().c_str(), StoredHosting().c_str(), g.limit0.c_str(), g.hosting0.c_str());
    return {};
}

// The window follows a pick: its connection type and player limit are those picked, and the line under the answers says how the
// picked connection is set up.
WindowVerdict Follows(const std::string& limit, bool direct) {
    if (HSS::PickedLimit() != limit || HSS::OpenPortGame() != direct)
        return Say(WindowEnd::Fail, "the choice did not reach the window: it holds limit %s and %s", HSS::PickedLimit().c_str(),
                   HSS::OpenPortGame() ? "port forwarding" : "NAT traversal");
    std::wstring shown;
    if (!ui::mod_settings::calls::GetText(HSS::StatusText(), L"TextBlock", L"GetText", shown))
        return Say(WindowEnd::Invalid, "the window's line could not be read");
    const std::string line = coop::text::ToUtf8(shown);
    if (line != HSS::ServicesOffLine() && line.find(HSS::ConnectionHint(direct)) == std::string::npos)
        return Say(WindowEnd::Fail, "the line under the answers does not follow the connection picked: '%s'", line.c_str());
    const std::string port = std::to_string(static_cast<unsigned>(coop::host_start::PlayerListenPort()));
    if (direct && line != HSS::ServicesOffLine() && line.find(port) == std::string::npos)
        return Say(WindowEnd::Fail, "the line for port forwarding does not name port %s: '%s'", port.c_str(), line.c_str());
    return ConfigUntouched("after a pick");
}

// The drop-downs and the window show the stored answers.
WindowVerdict ShowsStored(const char* when) {
    if (NR::ComboChoice(HSS::LimitCombo()) != LimitIndex(g.limit0) ||
        NR::ComboChoice(HSS::TypeCombo()) != (Direct0() ? 1 : 0) || HSS::PickedLimit() != g.limit0 ||
        HSS::OpenPortGame() != Direct0())
        return Say(WindowEnd::Fail, "%s the window does not show the stored limit %s and %s", when, g.limit0.c_str(),
                   g.hosting0.c_str());
    return {};
}

// The Player limit list is opened and `vk` posted to it. Escape only takes the list down; Enter is the list's, which closes with
// the value kept. Judged one game-thread drain after the window procedure has handed the key over: the window's own handler has
// run by then. The list itself goes when Slate has seen the keyboard leave it, which is waited for.
WindowVerdict KeyOnList(unsigned vk, Phase next) {
    const char* const key = vk == VK_RETURN ? "Enter" : "Escape";
    void* const combo = HSS::LimitCombo();
    if (g.sub == Sub::Aim || g.sub == Sub::Held) {
        bool released = false;
        const WindowVerdict v = Press(combo, "the Player limit drop-down", Sub::Held, released);
        if (released) {
            g.sub = Sub::WaitOpen;
            g.ticks = 0;
        }
        return v;
    }
    if (g.sub == Sub::WaitOpen) {
        if (!NR::ComboOpen(combo)) return Waited("the drop-down's list never opened for a key");
        g.keysBefore = NK::ModalKeysSeen();
        g.passedBefore = NK::EntersPassed();
        g.armedBefore = coop::host_intent::Tallies().armed;
        g.keySeen = false;
        if (!GW::PostKeyDown(vk) || !GW::PostKeyUp(vk))
            return Say(WindowEnd::Invalid, "the game window was not found to post to");
        g.sub = Sub::WaitKey;
        g.ticks = 0;
        return {};
    }
    if (!g.keySeen) {
        if (NK::ModalKeysSeen() == g.keysBefore) return Waited("the key posted to an open list was never handed over");
        g.keySeen = true;
        g.seenSerial = GT::DrainSerial();
        return {};
    }
    if (GT::DrainSerial() < g.seenSerial + 1) return {};
    if (!HSS::IsOpen()) return Say(WindowEnd::Fail, "%s on an open list closed the window", key);
    if (coop::host_intent::Tallies().armed != g.armedBefore)
        return Say(WindowEnd::Fail, "%s on an open list armed a host intent: the window hosted", key);
    if (vk == VK_RETURN && NK::EntersPassed() == g.passedBefore)
        return Say(WindowEnd::Fail, "Enter on an open list was taken by the window, not left to the list");
    if (NR::ComboOpen(combo)) return Waited("the list never went down after a key");
    if (HSS::PickedLimit() != kLimit) return Say(WindowEnd::Fail, "%s on an open list changed the player limit to %s", key,
                                                 HSS::PickedLimit().c_str());
    UE_LOGI("hs_drill: rows: %s on an open list took only the list down", key);
    Next(next);
    return {};
}

// One of the two picks of a round: the limit first, then the type, each judged as it lands.
WindowVerdict PickPhase(bool limit, Phase next) {
    bool picked = false;
    const int want = limit ? LimitIndex(kLimit) : (Direct0() ? 0 : 1);
    const WindowVerdict v = Pick(limit ? HSS::LimitCombo() : HSS::TypeCombo(), want, limit ? LimitCount() : 2,
                                 limit ? "the Player limit drop-down" : "the Connection type drop-down", picked);
    if (!picked) return v;
    const WindowVerdict f = Follows(kLimit, limit ? Direct0() : !Direct0());
    if (f.end != WindowEnd::Going) return f;
    UE_LOGI("hs_drill: rows: the %s was picked from its list", limit ? "player limit 8" : "other connection type");
    Next(next);
    return {};
}

}  // namespace

bool RowsArm() {
    static const bool s = cfg::ResolveEnum(::coop::config_registry::rows::hs_drill_rows) != "off";
    return s;
}

WindowVerdict RowsTick() {
    if (PortRowArm())
        return Say(WindowEnd::Invalid, "hs_drill_rows stands in place of the window's key steps: run it without hs_drill_port");
    if (coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_rehost))
        return Say(WindowEnd::Invalid, "hs_drill_rows judges one hosting: run it without hs_drill_rehost");
    switch (g.phase) {
        case Phase::Stored: {
            if (!HSS::IsOpen()) return Waited("the window never opened");
            g.limit0 = StoredLimit();
            g.hosting0 = StoredHosting();
            if (g.limit0 == kLimit)
                return Say(WindowEnd::Invalid, "the stored player limit is already %s: nothing to pick", kLimit);
            if (LimitIndex(g.limit0) < 0)
                return Say(WindowEnd::Invalid, "the stored player limit %s is none of the row's choices", g.limit0.c_str());
            const WindowVerdict v = ShowsStored("at first");
            if (v.end != WindowEnd::Going) return v;
            UE_LOGI("hs_drill: rows: the window opens on limit %s and %s", g.limit0.c_str(), g.hosting0.c_str());
            Next(Phase::Limit);
            return {};
        }
        case Phase::Limit:      return PickPhase(true, Phase::Type);
        case Phase::Type:       return PickPhase(false, Phase::EscapeOnList);
        case Phase::EscapeOnList: return KeyOnList(VK_ESCAPE, Phase::EnterOnList);
        case Phase::EnterOnList:  return KeyOnList(VK_RETURN, Phase::Back);
        case Phase::Back: {
            bool released = false;
            const WindowVerdict v = Press(HSS::BackButton(), "Back", Sub::Held, released);
            if (released) {
                g.phase = Phase::Closing;
                g.ticks = 0;
            }
            return v;
        }
        case Phase::Closing: {
            if (HSS::IsOpen()) return Waited("Back did not close the window");
            const WindowVerdict v = ConfigUntouched("after Back");
            if (v.end != WindowEnd::Going) return v;
            Next(Phase::Reopened);
            return Say(WindowEnd::Press, "rows: Back wrote nothing; the bar is pressed again");
        }
        case Phase::Reopened: {
            if (!HSS::IsOpen()) return Waited("the window never opened again");
            const WindowVerdict v = ShowsStored("opened again,");
            if (v.end != WindowEnd::Going) return v;
            UE_LOGI("hs_drill: rows: the window opened again on the stored answers");
            Next(Phase::LimitAgain);
            return {};
        }
        case Phase::LimitAgain: return PickPhase(true, Phase::TypeAgain);
        case Phase::TypeAgain:  return PickPhase(false, Phase::Done);
        case Phase::Done:       return Say(WindowEnd::Done, "the rows' leg is done");
    }
    return {};
}

void RowsPutBack() {
    if (!RowsArm() || g.limit0.empty()) return;   // the leg never began
    cfg::SetValue(::coop::config_registry::rows::net_lobby_hosting, g.hosting0.c_str());
    cfg::SetServerRow(::coop::config_registry::rows::net_max_players.row, g.limit0.c_str());
}

bool RowsHostHolds(std::string& why) {
    const bool direct = !Direct0();
    const std::string wantHosting = direct ? "direct" : "auto";
    const unsigned open = coop::host_code::Now().openPort;
    const unsigned wantOpen = direct ? coop::host_start::PlayerListenPort() : 0u;
    char text[300];
    if (StoredLimit() != kLimit || StoredHosting() != wantHosting) {
        std::snprintf(text, sizeof(text), "Host wrote limit %s and %s, not the %s and %s picked", StoredLimit().c_str(),
                      StoredHosting().c_str(), kLimit, wantHosting.c_str());
    } else if (coop::net::player_limit::Max() != std::atoi(kLimit)) {
        std::snprintf(text, sizeof(text), "the session seats %d, not %s", coop::net::player_limit::Max(), kLimit);
    } else if (open != wantOpen) {
        std::snprintf(text, sizeof(text), "the open port is %u and the picked connection's is %u (0: NAT traversal)", open,
                      wantOpen);
    } else {
        UE_LOGI("hs_drill: rows: the session seats %s and its open port is %u (0: NAT traversal)", kLimit, open);
        return true;
    }
    why = text;
    return false;
}

}  // namespace detail
}  // namespace coop::dev::hs_drill
