// coop/dev/mod_settings_drill_menuline.cpp -- see coop/dev/mod_settings_drill.h (menuline). One launch at the main menu, booted
// with multiplayer_menu_off on through its environment twin: Start game is pressed with posted mouse messages and, when it opens,
// our Join a game line must be absent and the host bar must stand; the row is then flipped off and on and the line follows,
// ui.hide_thanks takes the thanks roll away and brings it back, and the server browser opens by its own call. The reds
// (mod_settings_drill_red): menuline puts the old return at boot back, thanks keeps the roll shown; each must end FAIL.

#include "coop/dev/mod_settings_drill.h"

#include "mod_settings_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "ui/host_bar.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/server_browser_surface.h"
#include "ui/thanks_roll.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/level_name.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <optional>

namespace coop::dev::mod_settings_drill {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace MM = coop::multiplayer_menu;
namespace RV = coop::rig_verdict;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;

using detail::kTag;

constexpr const char* kVerdictTag = "mod-settings-menuline";
// The menu's boot and each later wait; a bound ends INVALID only.
constexpr uint64_t kReadyBoundMs = 240000, kBoundMs = 60000;
// Menu passes: a row the menu has not taken after kTakePasses is judged as it stands; the roll, built at most once a second,
// and the browser are each given kShowPasses.
constexpr uint32_t kTakePasses = 120, kShowPasses = 600;
constexpr int      kStartPage = 9;   // ui_menu_C::switcher_widgets: the page Start game opens

enum class Step { WaitMenu, Press, StartOpen, LineShown, LineHidden, RollThere, RollHidden, RollShown, Browser, Done };
enum class PStep { Aim, Down, Up };

Step     g_step = Step::WaitMenu;
PStep    g_pstep = PStep::Aim;
uint64_t g_stepMs = 0;
uint32_t g_basePasses = 0;     // the menu passes at the step's start
uint32_t g_takenAt = 0;        // the menu passes when the row the step wrote was seen taken (0 = not yet)
bool     g_wroteLine = false;  // the drill has written multiplayer_menu_off: its ini line goes at the verdict
bool     g_wroteThanks = false;   // ... and ui.hide_thanks
PC::Aim  g_aim;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_basePasses = MM::MenuPasses();
    g_takenAt = 0;
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    char what[300];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    ui::native_pointer::Release();
    // The environment twin the run set answers again once the drill's own values are gone.
    if (g_wroteLine) CF::ResetValue(CR::rows::multiplayer_menu_off);
    if (g_wroteThanks) CF::ResetValue(CR::rows::ui_hide_thanks);
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s %s", kTag, word, what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

// A row written as the settings screen's Apply writes it, then the next step.
void SetRow(const CR::FlagRow& row, bool on, bool& wrote, Step next) {
    if (CF::SetValue(row, on ? "1" : "0") == CF::SetResult::Refused) {
        Finish(RV::Outcome::Invalid, "a row the drill writes refused the value");
        return;
    }
    wrote = true;
    Go(next);
}

// Whether a step after a row write can be judged: at the first menu pass after the row was taken, or, for a row the menu never
// takes, after kTakePasses.
bool Due(bool taken) {
    const uint32_t passes = MM::MenuPasses();
    if (!taken) return passes - g_basePasses >= kTakePasses;
    if (g_takenAt == 0) g_takenAt = passes;
    return passes > g_takenAt;
}

// ESlateVisibility: neither Collapsed (1) nor Hidden (2).
bool Visible(const std::optional<uint8_t>& vis) { return vis && *vis != 1 && *vis != 2; }

// The check of a hidden line: no line of ours on the menu, the host bar on Start game.
bool HiddenCheck(void* menu, const char*& why) {
    if (Visible(MM::ButtonVisibility())) {
        why = "the Join a game line is on the menu";
        return false;
    }
    if (!ui::host_bar::Placed(menu)) {
        why = "there is no host bar on the Start game screen";
        return false;
    }
    return true;
}

// Start game pressed as a player presses it: the pointer on the button, the press read, the release.
void Press(void* menu) {
    void* const button = NS::DonorField(menu, L"button_start");
    switch (g_pstep) {
    case PStep::Aim:
        switch (PC::AimAtWidget(g_aim, button)) {
        case PC::Aimed::Wait:
        case PC::Aimed::Covered:  return;   // the menu is still settling: asked again until the step's bound
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::On:       g_pstep = PStep::Down; return;
        }
        return;
    case PStep::Down:
        switch (PC::PostDown(g_aim, button)) {
        case PC::Pressed::Sent:     g_pstep = PStep::Up; return;
        case PC::Pressed::Moved:    g_pstep = PStep::Aim; return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        return;
    case PStep::Up:
        switch (PC::AwaitPress(g_aim, button, "Start game")) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   g_pstep = PStep::Aim; return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::StartOpen);
        return;
    }
}

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitMenu ? kReadyBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        Finish(RV::Outcome::Invalid, "timed out in step %d (%u menu passes since it began)", static_cast<int>(g_step),
               MM::MenuPasses() - g_basePasses);
        return;
    }

    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
    const char* why = "";

    switch (g_step) {
    case Step::WaitMenu:
        // The main menu proper, by the game's own level test, with the travel to it over.
        if (ue_wrap::game_thread::TransparentBypassActive() || ue_wrap::engine::CurrentLevelName() != L"menu" ||
            !NS::DonorField(menu, L"umg_saveSlots") || !NS::DonorField(menu, L"button_start")) return;
        if (!CF::ResolveFlag(CR::rows::multiplayer_menu_off)) {
            Finish(RV::Outcome::Invalid, "multiplayer_menu_off is not on at boot: run with --config multiplayer_menu_off=1");
            return;
        }
        coop::dev::drill_cursor::EnsureInstalled();
        if (!coop::dev::drill_cursor::Installed()) {
            Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
            return;
        }
        Go(Step::Press);
        return;

    case Step::Press:
        Press(menu);
        return;

    case Step::StartOpen: {
        const std::optional<int32_t> page = ue_wrap::umg::SwitcherIndex(NS::DonorField(menu, L"switcher_widgets"));
        if (!page || *page != kStartPage) return;
        // The game's menu is live and Start game is open: what the menu lacks now, the boot with the row on took from it.
        if (!HiddenCheck(menu, why)) {
            Finish(RV::Outcome::Fail, "Start game opened after a boot with the line hidden and %s", why);
            return;
        }
        if (MM::MenuPasses() == 0) {
            Finish(RV::Outcome::Fail, "Start game opened and no pass of ours ran on the live menu");
            return;
        }
        UE_LOGI("%s: leg boot ok -- no line of ours on the menu, the host bar on Start game", kTag);
        SetRow(CR::rows::multiplayer_menu_off, false, g_wroteLine, Step::LineShown);
        return;
    }

    case Step::LineShown: {
        if (!Due(!MM::IsLineHidden())) return;
        const std::optional<uint8_t> vis = MM::ButtonVisibility();
        if (!vis || *vis != 0 || !ui::host_bar::Placed(menu)) {
            Finish(RV::Outcome::Fail, "row off: the line did not come back visible beside the host bar");
            return;
        }
        UE_LOGI("%s: leg row off ok -- the line is on the menu", kTag);
        SetRow(CR::rows::multiplayer_menu_off, true, g_wroteLine, Step::LineHidden);
        return;
    }

    case Step::LineHidden:
        if (!Due(MM::IsLineHidden())) return;
        if (!HiddenCheck(menu, why)) {
            Finish(RV::Outcome::Fail, "row on again: %s", why);
            return;
        }
        UE_LOGI("%s: leg row on again ok -- the line left the menu", kTag);
        Go(Step::RollThere);
        return;

    case Step::RollThere:
        // The roll must be there to be taken away: a roll that never stood would make the next step pass by itself.
        if (Visible(ui::thanks_roll::RootVisibility())) {
            SetRow(CR::rows::ui_hide_thanks, true, g_wroteThanks, Step::RollHidden);
            return;
        }
        if (MM::MenuPasses() - g_basePasses >= kShowPasses)
            Finish(RV::Outcome::Fail, "the thanks roll was not visible after %u menu passes with its row off", kShowPasses);
        return;

    case Step::RollHidden:
        if (!Due(ui::thanks_roll::IsHidden())) return;
        if (Visible(ui::thanks_roll::RootVisibility())) {
            Finish(RV::Outcome::Fail, "thanks row on: the thanks roll is still visible");
            return;
        }
        if (!Visible(MM::VersionLabelVisibility())) {
            Finish(RV::Outcome::Fail, "thanks row on: the version label went with the roll");
            return;
        }
        UE_LOGI("%s: leg thanks row on ok -- the roll is away, the version label stays", kTag);
        SetRow(CR::rows::ui_hide_thanks, false, g_wroteThanks, Step::RollShown);
        return;

    case Step::RollShown:
        if (!Due(!ui::thanks_roll::IsHidden())) return;
        if (!Visible(ui::thanks_roll::RootVisibility())) {
            Finish(RV::Outcome::Fail, "thanks row off: the thanks roll did not come back");
            return;
        }
        UE_LOGI("%s: leg thanks row off ok -- the roll is back", kTag);
        ui::server_browser_surface::Open();
        Go(Step::Browser);
        return;

    case Step::Browser:
        if (ui::server_browser_surface::IsOpen()) {
            Finish(RV::Outcome::Pass, "booted with the row on, our line is absent, the host bar stands on Start game and the server "
                                      "browser opens; the line and the thanks roll follow their rows without a restart");
            return;
        }
        if (MM::MenuPasses() - g_basePasses >= kShowPasses)
            Finish(RV::Outcome::Fail, "the server browser did not open in %u menu passes", kShowPasses);
        return;

    case Step::Done:
        return;
    }
}

}  // namespace

bool OldBootReturn() {
    static const bool s = CF::ResolveEnum(CR::rows::mod_settings_drill) == "menuline" &&
                          detail::RedNow() == detail::RedArm::MenuLine;
    return s;
}

bool ThanksRollKept() {
    static const bool s = CF::ResolveEnum(CR::rows::mod_settings_drill) == "menuline" &&
                          detail::RedNow() == detail::RedArm::Thanks;
    return s;
}

namespace detail::menuline {
void OnFrameTail() { Tick(); }
}  // namespace detail::menuline

}  // namespace coop::dev::mod_settings_drill
