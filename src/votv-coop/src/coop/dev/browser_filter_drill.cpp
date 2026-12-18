// coop/dev/browser_filter_drill.cpp -- see coop/dev/browser_filter_drill.h.

#include "coop/dev/browser_filter_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/posted_click.h"
#include "coop/game_build/game_build.h"
#include "coop/net/lobby_client.h"
#include "coop/net/master_slots.h"
#include "coop/net/protocol.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/server_browser_filter.h"
#include "ui/server_browser_panels.h"
#include "ui/server_browser_rows.h"
#include "ui/server_browser_table.h"
#include "ui/server_browser_surface.h"
#include "ui/server_browser_tabs.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace coop::dev::browser_filter_drill {
namespace {

namespace RV   = coop::rig_verdict;
namespace F    = ui::server_browser_filter;
namespace Rows = ui::server_browser_rows;
namespace Table = ui::server_browser_table;
namespace PC   = coop::dev::posted_click;
namespace TB   = ui::server_browser_tabs;
namespace sm   = coop::session_manager;
namespace slots = coop::net::master_slots;
using Row = coop::net::lobby::LobbyRow;

constexpr const char* kTag = "browser-filter";
// Every wait of the drill is bounded by this, counted from the step's own start: a step that waits on something that
// never comes ends INVALID and names it. The menu is up and the master's first list in within a boot's worth of ticks.
constexpr uint64_t kBoundMs = 90000;

enum class Arm { Off, Green, Tabs, Row, RedIncompatible, RedLocked, RedIni, RedHint };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::browser_filter_drill);
        if (s == "green") return Arm::Green;
        if (s == "tabs") return Arm::Tabs;
        if (s == "row") return Arm::Row;
        if (s == "red_incompatible") return Arm::RedIncompatible;
        if (s == "red_locked") return Arm::RedLocked;
        if (s == "red_ini") return Arm::RedIni;
        if (s == "red_hint") return Arm::RedHint;
        return Arm::Off;
    }();
    return a;
}

// One press: the box, and the state of both boxes the press must leave.
struct Leg {
    F::Filter   box;
    bool        hideIncompatible;
    bool        hideLocked;
    const char* says;
};
constexpr Leg kLegs[] = {
    {F::Filter::Incompatible, true,  false, "incompatible checked"},
    {F::Filter::Incompatible, false, false, "incompatible unchecked"},
    {F::Filter::Locked,       false, true,  "locked checked"},
    {F::Filter::Incompatible, true,  true,  "both checked"},
};
constexpr int kLegCount = static_cast<int>(std::size(kLegs));

enum class Step {
    WaitReady, WaitShown, JudgeStart, Settle, Hint, RowHover, Down, Up, WaitFlip, JudgeLeg, Away, Done
};

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:  return "the MULTIPLAYER button to be injected";
    case Step::WaitShown:  return "the browser to show with the master's list painted";
    case Step::JudgeStart: return "the list to be painted for the start state";
    case Step::Settle:     return "the posted pointer to be on the control";
    case Step::Hint:       return "the status pane to explain the checkbox under the pointer";
    case Step::RowHover:   return "the list to read the row under the pointer as hovered (Slate raised no hover on the row's button)";
    case Step::Down:       return "the button-down message to be posted";
    case Step::Up:         return "the button-up message to be posted";
    case Step::WaitFlip:   return "the press to take effect";
    case Step::JudgeLeg:   return "the list to be painted after the press";
    case Step::Away:       return "the status pane to drop the explanation once the pointer left the checkbox";
    case Step::Done:       return "nothing";
    }
    return "?";
}

// Game thread only: Tick is called from the menu tick.
Step     g_step = Step::WaitReady;
uint64_t g_stepMs = 0;   // when the current step began
int      g_leg = 0;
bool     g_before = false;   // the pressed box's state before the press
int      g_tabTarget = -1;   // the `tabs` arm: the slot of the tab it presses
constexpr int kRowPressed = 1;   // the `row` arm presses the second row
std::string g_rowId;             // ...and the lobby that row shows, which the press must choose
// The pointer is posted as window messages in the game window's client pixels, never moved on the OS
// (coop/dev/posted_click, which also corrects the post until it lands on the box).
PC::Aim  g_aim;
bool     g_awayPosted = false;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// Says the verdict and gives the pointer back to the OS, whatever the verdict.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

// The version pair's equality rule (game target, game build, build number), stated on the row's fields apart from the
// code under test.
bool OracleIncompatible(const Row& r) {
    return (!r.game.empty() && r.game != sm::GameTarget()) || coop::game_build::DiffersFromOurs(r.gameBuild) ||
           (r.proto > 0 && r.proto != static_cast<int>(coop::net::kProtocolVersion));
}

enum class Read { Wait, Ok, Bad, Unusable };

// The list as painted against the master's own rows, under a state of the boxes. `why` says what differs.
Read JudgeList(bool hideIncompatible, bool hideLocked, bool needMixedRows, std::string& why) {
    if (sm::RowsGeneration() != Rows::PaintedGeneration()) return Read::Wait;   // a fetch is not painted yet
    std::vector<Row> raw;
    sm::CopyRows(raw);
    int bad = 0, locked = 0, leaves = 0;
    for (const Row& r : raw) {
        const bool b = OracleIncompatible(r);
        bad += b ? 1 : 0;
        locked += r.locked ? 1 : 0;
        leaves += ((hideLocked && r.locked) || (hideIncompatible && b)) ? 1 : 0;
    }
    const int total = static_cast<int>(raw.size());
    if (needMixedRows && (bad == 0 || locked == 0 || bad + locked >= total)) {
        why = "the master's list cannot tell the boxes apart: " + std::to_string(total) + " servers, " +
              std::to_string(bad) + " incompatible, " + std::to_string(locked) + " locked";
        return Read::Unusable;
    }
    const int wantShown = total - leaves;
    const int shown = Rows::ShownRows();
    const int hidden = Rows::HiddenRows();
    if (shown == wantShown && hidden == leaves) return Read::Ok;
    why = "the list shows " + std::to_string(shown) + " and hides " + std::to_string(hidden) + ", the master's " +
          std::to_string(total) + " servers (" + std::to_string(bad) + " incompatible, " + std::to_string(locked) +
          " locked) give " + std::to_string(wantShown) + " and " + std::to_string(leaves);
    return Read::Bad;
}

// The ini FILE's value of `key`, from its last line that sets it: what a relaunch would read, apart from the runtime layer
// that every Resolve answers from first. False when no line sets it.
bool IniFileValue(const char* key, std::string& value) {
    std::vector<std::string> lines;
    if (coop::config::ListLiveIniLines(lines) != 0) return false;
    const auto trim = [](std::string s) {
        const size_t b = s.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) return std::string();
        return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
    };
    bool found = false;
    for (const std::string& raw : lines) {
        const size_t eq = raw.find('=');
        if (eq == std::string::npos || trim(raw.substr(0, eq)) != key) continue;
        std::string v = trim(raw.substr(eq + 1));
        const size_t cut = v.find_first_of(" \t;#");
        if (cut != std::string::npos) v.resize(cut);
        value = v;
        found = true;
    }
    return found;
}

// Whether the ini file holds `key` as `want` (a flag row's "1" or "0"); no line at all is the row's default, off.
bool IniFileHolds(const char* key, bool want) {
    std::string v;
    if (!IniFileValue(key, v)) return !want;
    return v == (want ? "1" : "0");
}

// The boxes' state against what the leg leaves, and with `inFile` the ini file's two lines too: a press must have been
// written where a relaunch reads it.
bool StateIs(bool hideIncompatible, bool hideLocked, bool inFile, std::string& why) {
    const bool fi = F::Hides(F::Filter::Incompatible), fl = F::Hides(F::Filter::Locked);
    const char* const ki = coop::config_registry::rows::browser_hide_incompatible.row->key;
    const char* const kl = coop::config_registry::rows::browser_hide_locked.row->key;
    const bool filed = !inFile || (IniFileHolds(ki, hideIncompatible) && IniFileHolds(kl, hideLocked));
    if (fi == hideIncompatible && fl == hideLocked && filed) return true;
    why = std::string("the boxes read incompatible=") + (fi ? "on" : "off") + " locked=" + (fl ? "on" : "off") +
          ", wanted " + (hideIncompatible ? "on" : "off") + "/" + (hideLocked ? "on" : "off") +
          (filed ? "" : "; the ini file does not hold both rows as wanted");
    return false;
}

}  // namespace

bool Disabled(Fix fix) {
    const Arm a = WhichArm();
    switch (fix) {
    case Fix::Incompatible: return a == Arm::RedIncompatible;
    case Fix::Locked:       return a == Arm::RedLocked;
    case Fix::Persist:      return a == Arm::RedIni;
    case Fix::Hint:         return a == Arm::RedHint;
    }
    return false;
}

bool BindOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_filter_bind_off);
    return s;
}

void OnMenuGone() {
    // Before the hold nothing leaks, and the run waits on its own bound; held, no tick will come to give it back.
    if (WhichArm() == Arm::Off || g_step == Step::Done || !ui::native_pointer::Held()) return;
    Finish(RV::Outcome::Invalid, (std::string("the menu was destroyed while waiting for ") + StepWaits(g_step)).c_str());
}

void Tick(void* menu, bool shown) {
    if (WhichArm() == Arm::Off || g_step == Step::Done || !menu) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();

    if (::GetTickCount64() - g_stepMs > kBoundMs) {
        RV::Say(kTag, RV::Outcome::Invalid, "timed out waiting for %s (step %d, leg %d)", StepWaits(g_step),
                static_cast<int>(g_step), g_leg);
        ui::native_pointer::Release();
        Go(Step::Done);
        return;
    }

    const Leg* const legs = kLegs;
    std::string why;
    // The widget the arm presses, read fresh where it is aimed at and again where the press is posted.
    const auto pressed = [&]() -> void* {
        return WhichArm() == Arm::Tabs  ? TB::Tab(g_tabTarget)
               : WhichArm() == Arm::Row ? Table::Button(kRowPressed)
                                        : F::Box(legs[g_leg].box);
    };

    switch (g_step) {
    case Step::WaitReady:
        // The button is part of the way a player opens the browser, so it must exist before the browser opens.
        if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
        // A tab and a box are UButtons, which hover and complete a click only while Slate reads the held pointer through
        // the drill's cursor.
        coop::dev::drill_cursor::EnsureInstalled();
        if (!coop::dev::drill_cursor::Installed()) {
            Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
            return;
        }
        // The run starts from cleared boxes whatever the ini holds, set before the screen shows so its first paint is of
        // the cleared list.
        if (WhichArm() != Arm::Tabs && (F::Hides(F::Filter::Incompatible) || F::Hides(F::Filter::Locked))) {
            UE_LOGI("browser-filter: setup -- clearing boxes the last run left checked");
            F::SetHides(F::Filter::Incompatible, false);
            F::SetHides(F::Filter::Locked, false);
        }
        UE_LOGI("browser-filter: arm %d -- opening the browser the way the MULTIPLAYER button does",
                static_cast<int>(WhichArm()));
        ui::server_browser_surface::Open();
        Go(Step::WaitShown);
        return;

    case Step::WaitShown:
        // The master's list is in once the rows have answered and the painted generation caught up with it; the tabs
        // arm presses a tab and needs no list.
        if (!shown) return;
        if (WhichArm() != Arm::Tabs && (!sm::RowsHaveData() || sm::RowsGeneration() != Rows::PaintedGeneration())) return;
        Go(Step::JudgeStart);
        return;

    case Step::JudgeStart: {
        if (WhichArm() == Arm::Row) {
            // The list is painted (WaitShown), so a missing second row is the master's list, not the screen's.
            if (Rows::ShownRows() <= kRowPressed) {
                Finish(RV::Outcome::Invalid, "the list shows fewer than two servers: there is no second row to press");
                return;
            }
            if (Rows::SelectedId()[0] != '\0') {
                Finish(RV::Outcome::Invalid, "a row was already chosen before the press");
                return;
            }
            g_rowId = Rows::RowId(kRowPressed);
            if (g_rowId.empty()) {
                Finish(RV::Outcome::Fail, "the second row carries no lobby");
                return;
            }
            UE_LOGI("browser-filter: row -- pressing the second row (lobby %s)", g_rowId.c_str());
            PC::Forget(g_aim);
            Go(Step::Settle);
            return;
        }
        if (WhichArm() == Arm::Tabs) {
            // The tab that is not chosen. A lab run reaches production on neither tab, so a production address is INVALID.
            g_tabTarget = 1 - slots::SelectedIndex();
            if (TB::Count() != 2 || g_tabTarget < 0 || g_tabTarget > 1) {
                Finish(RV::Outcome::Invalid, "the browser did not build the two master tabs");
                return;
            }
            if (slots::List()[static_cast<size_t>(g_tabTarget)].url == coop::net::kOfficialMaster) {
                Finish(RV::Outcome::Invalid, "the tab to press is the production master: set dev.public_master_override to a fixture");
                return;
            }
            UE_LOGI("browser-filter: tabs -- pressing the '%s' tab", slots::List()[static_cast<size_t>(g_tabTarget)].label.c_str());
            PC::Forget(g_aim);
            Go(Step::Settle);
            return;
        }
        if (!StateIs(false, false, false, why)) {
            Finish(RV::Outcome::Fail, ("start: " + why).c_str());
            return;
        }
        const Read r = JudgeList(false, false, true, why);
        if (r == Read::Wait) return;
        if (r == Read::Unusable) {
            Finish(RV::Outcome::Invalid, why.c_str());
            return;
        }
        if (r == Read::Bad) {
            Finish(RV::Outcome::Fail, ("start: " + why).c_str());
            return;
        }
        UE_LOGI("browser-filter: start ok -- the boxes come up unchecked and the list matches the master's rows");
        PC::Forget(g_aim);
        Go(Step::Settle);
        return;
    }

    case Step::Settle:
        // A held pointer needs no foreground window: the posted pointer is read back through the screens' own conversion
        // until it is on the control.
        switch (PC::AimAtWidget(g_aim, pressed())) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On:
            Go(WhichArm() == Arm::Tabs ? Step::Down : WhichArm() == Arm::Row ? Step::RowHover : Step::Hint);
            return;
        }
        return;

    case Step::RowHover:
        // The row's hover event is what Slate raises when the pointer is on its button inside the list's scroll box: a
        // pointer that is on the row (the aim confirmed it) and raises no hover is a button the list's scroll box never
        // delivered to, which is no verdict on the click, so this wait ends INVALID at its bound and names it.
        if (Table::HoveredRow() != kRowPressed) return;
        {
            // A refresh between the start and the hover may have reordered the list: the lobby the press is judged against
            // is the one the row under the pointer shows now.
            const std::string now = Rows::RowId(kRowPressed);
            if (now.empty()) {
                Finish(RV::Outcome::Fail, "the second row carries no lobby");
                return;
            }
            if (now != g_rowId)
                UE_LOGI("browser-filter: row -- the second row now shows lobby %s (was %s)", now.c_str(), g_rowId.c_str());
            g_rowId = now;
        }
        Go(Step::Down);
        return;

    case Step::Hint: {
        // The status pane explains the box the pointer is on, in the same words as the fallback's tooltip. The box's hover
        // event is the call that sets the explanation, so once the box reads hovered the browser is shown and the pane is
        // drawn and a missing or wrong explanation is the verdict, not a wait.
        const F::Filter box = legs[g_leg].box;
        if (!F::Hovered(box)) return;
        const char* const hint = ui::server_browser_panels::Hint();
        if (std::strcmp(hint, F::Explain(box)) != 0) {
            Finish(RV::Outcome::Fail, (std::string(legs[g_leg].says) + ": the pointer is on the box and the pane shows " +
                                       (hint[0] ? "another text" : "no explanation")).c_str());
            return;
        }
        Go(Step::Down);
        return;
    }

    case Step::Down:
        if (WhichArm() != Arm::Tabs && WhichArm() != Arm::Row) g_before = F::Hides(legs[g_leg].box);
        switch (PC::PostDown(g_aim, pressed())) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Settle); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        // The release is posted on the next tick: the press is the drill's own state, the messages reach the window in order.
        Go(Step::Up);
        return;

    case Step::Up:
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::WaitFlip);
        return;

    case Step::WaitFlip:
        if (WhichArm() == Arm::Row) {
            // Slate raises the row's click inside the message that carries the release: the effect is judged first, and
            // FAIL is said the moment that message has been handled and the row is not the chosen one (or at once when
            // another row was chosen).
            const char* const chosen = Rows::SelectedId();
            if (chosen[0] != '\0' && g_rowId != chosen) {
                Finish(RV::Outcome::Fail, ("the press on the second row chose another lobby (" + std::string(chosen) +
                                           ", the row shows " + g_rowId + ")").c_str());
            } else if (g_rowId == chosen) {
                Finish(RV::Outcome::Pass, "the second row was chosen on its own click");
            } else if (PC::ClickHandled(g_aim)) {
                Finish(RV::Outcome::Fail, "a click on the second row was handled and it was not chosen");
            }
            return;
        }
        if (WhichArm() == Arm::Tabs) {
            // Slate raises the tab's click inside the message that carries the release: the effect is judged first, and
            // FAIL is said the moment that message has been handled and the tab is still not the chosen one.
            if (slots::SelectedIndex() == g_tabTarget) {
                Finish(RV::Outcome::Pass, "the other master tab was chosen on its own click");
            } else if (PC::ClickHandled(g_aim)) {
                Finish(RV::Outcome::Fail, "a click on the other master tab was handled and it was not chosen");
            }
            return;
        }
        // The box's click handler flips it inside the message that carries the release: the effect is judged first, and FAIL
        // is said the moment that message has been handled and the box is as it was.
        if (F::Hides(legs[g_leg].box) == g_before) {
            if (PC::ClickHandled(g_aim))
                Finish(RV::Outcome::Fail, (std::string(legs[g_leg].says) + ": the click on the box was handled and it did not change").c_str());
            return;
        }
        Go(Step::JudgeLeg);
        return;

    case Step::JudgeLeg: {
        const Leg& leg = legs[g_leg];
        if (!StateIs(leg.hideIncompatible, leg.hideLocked, true, why)) {
            Finish(RV::Outcome::Fail, (std::string(leg.says) + ": " + why).c_str());
            return;
        }
        const Read r = JudgeList(leg.hideIncompatible, leg.hideLocked, false, why);
        if (r == Read::Wait) return;
        if (r != Read::Ok) {
            Finish(RV::Outcome::Fail, (std::string(leg.says) + ": " + why).c_str());
            return;
        }
        UE_LOGI("browser-filter: leg %d ok -- %s: the boxes, their rows and the list agree", g_leg, leg.says);
        if (++g_leg >= kLegCount) {
            Go(Step::Away);
            return;
        }
        PC::Forget(g_aim);
        Go(Step::Settle);
        return;
    }

    case Step::Away:
        // The pointer leaves the box: the pane drops the explanation it showed.
        if (!g_awayPosted) {
            g_awayPosted = true;
            if (!PC::Move(g_aim, 2, 2)) Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        if (ui::server_browser_panels::Hint()[0] != '\0') return;
        Finish(RV::Outcome::Pass, "start, incompatible, locked and both held");
        return;

    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::browser_filter_drill
