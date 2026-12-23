// coop/dev/menu_key_drill.cpp -- see coop/dev/menu_key_drill.h.

#include "coop/dev/menu_key_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/host_tools_drill_input.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ui/menu_key.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_dialog.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/mod_keys.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_surface.h"
#include "ui/window_filter.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

namespace coop::dev::menu_key_drill {
namespace {

namespace BS = ui::server_browser_surface;
namespace Hands = coop::dev::host_tools_drill::input;
namespace MK = ui::menu_key;
namespace MM = coop::multiplayer_menu;
namespace MS = ui::mod_settings;
namespace ND = ui::native_dialog;
namespace RV = coop::rig_verdict;
namespace UM = ue_wrap::ui_menu;

constexpr const char* kTag = "menu-key";
constexpr const char* kDialogTag = "menu_key_drill";
// A wait past its bound says INVALID, never FAIL. The two waits on the menu itself are given the longer one.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kReadyBoundMs = 240000;

// In the order run. A `...Held`, `Opened` or `Closed` step judges the press posted by the step before it.
enum class Step {
    Ready,
    Opened,
    DialogShown,
    DialogHeld,
    DialogGone,
    Closed,
    SettingsReady,
    SettingsUp,
    SettingsHeld,
    SettingsGone,
    BareDialogShown,
    BareDialogHeld,
    Done,
};

Step     g_step = Step::Ready;
uint64_t g_stepMs = 0;            // when the step's first tick ran
int      g_judged = 0;            // the presses answered before the one in hand
bool     g_answerSeen = false;    // the press in hand has been answered
uint32_t g_answerPass = 0;        // and the main-menu pass it was first seen on

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::menu_key_drill) == "on";
    return on;
}

bool RedOverDialog() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::menu_key_drill_red) == "over_dialog";
    return on;
}

const char* StepWaits(Step s) {
    switch (s) {
    case Step::Ready:           return "the bare main menu with the server browser built and closed";
    case Step::Opened:          return "the answer to the menu key on the bare menu";
    case Step::DialogShown:     return "a dialog over the server browser";
    case Step::DialogHeld:      return "the answer to the menu key under a dialog over the server browser";
    case Step::DialogGone:      return "the dialog over the server browser to go";
    case Step::Closed:          return "the answer to the menu key on the server browser";
    case Step::SettingsReady:   return "the game's Settings to be ready to open";
    case Step::SettingsUp:      return "the game's Settings page";
    case Step::SettingsHeld:    return "the answer to the menu key on the Settings page";
    case Step::SettingsGone:    return "the bare menu after the Settings page's Back";
    case Step::BareDialogShown: return "a dialog over the bare menu";
    case Step::BareDialogHeld:  return "the answer to the menu key under a dialog over the bare menu";
    case Step::Done:            break;
    }
    return "nothing";
}

void Go(Step s) {
    g_step = s;
    g_stepMs = 0;
}

// Says the verdict and puts back what the drill holds, whatever the verdict.
void Finish(RV::Outcome o, const char* what) {
    ND::Close(kDialogTag);
    ui::server_browser_native::Close();
    MK::DevSkipDialog(false);
    ui::window_filter::SetDrillForeground(false);
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

void Fail(const char* press) {
    char what[256];
    std::snprintf(what, sizeof(what), "the menu key %s answered '%s' and the server browser is %s", press, MK::DevAnswer(),
                  BS::IsOpen() ? "open" : "closed");
    Finish(RV::Outcome::Fail, what);
}

// The posted menu key, and the step that judges it.
void Press(Step judge) {
    g_judged = MK::DevPresses();
    g_answerSeen = false;
    if (!Hands::Key(ui::mod_keys::MenuVk())) {
        Finish(RV::Outcome::Invalid, "the game window was not found to post to");
        return;
    }
    Go(judge);
}

// The press in hand has been answered and a main-menu pass has run since: an open or close of the browser that the press
// asked for is performed in that pass, so what stands now is what the press left.
bool Settled() {
    if (MK::DevPresses() <= g_judged) return false;
    if (!g_answerSeen) {
        g_answerSeen = true;
        g_answerPass = MM::MenuPasses();
        return false;
    }
    return MM::MenuPasses() > g_answerPass;
}

bool AnsweredDialog() { return std::strcmp(MK::DevAnswer(), MK::kAnswerDialog) == 0; }

bool DialogGone() { return !ND::IsShown() && !ui::native_surface::ModalShown(); }

void OpenDialog() {
    ND::Spec spec;
    spec.tag = kDialogTag;
    spec.title = "Menu key drill";
    spec.body.push_back({"A dialog of the mod stands over the menu."});
    spec.buttons.push_back({"Back", ND::Role::Back, nullptr});
    ND::Open(std::move(spec));
}

// The game's Settings can be opened as another drill opens it: the sections' observers have settled and the screen is filled.
bool SettingsReady(void* menu) {
    const char* dead = "";
    const MS::WatchState w = MS::Watches(&dead);
    if (w == MS::WatchState::Pending) return false;
    if (w == MS::WatchState::Dead) {
        char what[160];
        std::snprintf(what, sizeof(what), "the watch on %s is dead", dead);
        Finish(RV::Outcome::Invalid, what);
        return false;
    }
    void* const settings = ui::native_screen::DonorField(menu, L"umg_settings");
    return settings && ue_wrap::field_io::ArrayPropertyNum(settings, L"sliders") > 0;
}

}  // namespace

void Tick(void* menu) {
    if (!On() || g_step == Step::Done) return;
    const uint64_t now = ::GetTickCount64();
    if (g_stepMs == 0) g_stepMs = now;
    const uint64_t bound = g_step == Step::Ready || g_step == Step::SettingsReady ? kReadyBoundMs : kBoundMs;
    if (now - g_stepMs > bound) {
        char what[160];
        std::snprintf(what, sizeof(what), "timed out waiting for %s", StepWaits(g_step));
        Finish(RV::Outcome::Invalid, what);
        return;
    }

    switch (g_step) {
    case Step::Ready:
        if (!MM::IsInjectedInto(menu) || BS::IsOpen() || ui::server_browser_native::BuildCount() == 0) return;
        // The key finds the menu through the gamemode, which the object index lists a few batches after the menu ticks.
        if (UM::GamemodeMenu() != menu) return;
        if (UM::MainPageBlocker(menu) || ui::native_surface::ModalShown()) return;
        ui::window_filter::SetDrillForeground(true);   // the rig's window need not have the focus
        Press(Step::Opened);
        return;

    case Step::Opened:
        if (!Settled()) return;
        if (!BS::IsOpen()) {
            Fail("on the bare menu");
            return;
        }
        MK::DevSkipDialog(RedOverDialog());
        OpenDialog();
        Go(Step::DialogShown);
        return;

    case Step::DialogShown:
        if (ND::IsShown()) Press(Step::DialogHeld);
        return;

    case Step::DialogHeld:
        if (!Settled()) return;
        if (!AnsweredDialog() || !BS::IsOpen()) {
            Fail("under a dialog over the server browser");
            return;
        }
        ND::Close(kDialogTag);
        Go(Step::DialogGone);
        return;

    case Step::DialogGone:
        if (DialogGone()) Press(Step::Closed);
        return;

    case Step::Closed:
        if (!Settled()) return;
        if (BS::IsOpen()) {
            Fail("on the server browser");
            return;
        }
        Go(Step::SettingsReady);
        return;

    case Step::SettingsReady:
        if (!SettingsReady(menu)) return;
        if (!MS::PressSettings(menu)) {
            Finish(RV::Outcome::Invalid, "the main menu's Settings button event was refused");
            return;
        }
        Go(Step::SettingsUp);
        return;

    case Step::SettingsUp:
        if (const char* failure = MS::BuildFailure()) {
            Finish(RV::Outcome::Invalid, failure);
            return;
        }
        if (MS::Built() && UM::MainPageBlocker(menu)) Press(Step::SettingsHeld);
        return;

    case Step::SettingsHeld:
        if (!Settled()) return;
        if (BS::IsOpen() || std::strncmp(MK::DevAnswer(), "nothing", 7) != 0) {
            Fail("on the Settings page");
            return;
        }
        if (!MS::DevPressBack()) {
            Finish(RV::Outcome::Invalid, "the Settings screen's Back event was refused");
            return;
        }
        Go(Step::SettingsGone);
        return;

    case Step::SettingsGone:
        if (UM::MainPageBlocker(menu)) return;
        OpenDialog();
        Go(Step::BareDialogShown);
        return;

    case Step::BareDialogShown:
        if (ND::IsShown()) Press(Step::BareDialogHeld);
        return;

    case Step::BareDialogHeld: {
        if (!Settled()) return;
        if (!AnsweredDialog() || BS::IsOpen()) {
            Fail("under a dialog over the bare menu");
            return;
        }
        const std::string what = std::string("the menu key opened and closed the server browser and left a dialog and the Settings "
                                             "page alone, ") + (MM::IsLineHidden() ? "the line hidden" : "the line shown");
        Finish(RV::Outcome::Pass, what.c_str());
        return;
    }

    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::menu_key_drill
