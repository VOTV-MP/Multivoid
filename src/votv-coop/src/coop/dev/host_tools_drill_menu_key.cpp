// coop/dev/host_tools_drill_menu_key.cpp -- see coop/dev/host_tools_drill_shared.h. The menu key at the start of each
// script: a posted menu key (F1) opens the window and closes it, and does nothing with the pause menu up or a dialog of ours up.

#include "host_tools_drill_shared.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/host_tools_drill_input.h"
#include "mod_settings_drill_detail.h"   // pause::SendEscape
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/menu_key.h"
#include "ui/native_dialog.h"
#include "ui/mod_keys.h"
#include "ui/pause_menu_state.h"
#include "ui/window_filter.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace coop::dev::host_tools_drill {
namespace {

namespace Hands = coop::dev::host_tools_drill::input;
namespace MK = ui::menu_key;
namespace ND = ui::native_dialog;
namespace PM = ui::pause_menu_state;
namespace PS = coop::dev::mod_settings_drill::detail::pause;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace W  = ui::host_tools::window;

constexpr const char* kDialogTag = "host_tools_drill";

int  g_judged = 0;          // the presses answered before the one in hand
bool g_pauseUp = false;     // the checks opened the pause menu
bool g_dialogUp = false;    // and a dialog

bool RedOverDialog() {
    static const bool on =
        coop::config::ResolveEnum(::coop::config_registry::rows::host_tools_drill_red) == "f1_over_dialog";
    return on;
}

// The posted menu key, and the next step.
void PressMenuKey() {
    g_judged = MK::DevPresses();
    Posted(Hands::Key(ui::mod_keys::CheatMenuVk()));
    Next();
}

bool Answered() { return Await(MK::DevPresses() > g_judged, "a posted menu key was not answered"); }

// The press changed nothing and said why.
bool Refused(const char* answer, const char* with) {
    if (!W::IsOpen() && std::strcmp(MK::DevAnswer(), answer) == 0) return true;
    Finish(RV::Outcome::Fail, "the menu key with %s up answered '%s' and the window is %s", with, MK::DevAnswer(),
           W::IsOpen() ? "open" : "shut");
    return false;
}

void OpenDialog() {
    ND::Spec spec;
    spec.tag = kDialogTag;
    spec.title = "Tools window drill";
    spec.body.push_back({"A dialog of the mod stands over the world."});
    spec.buttons.push_back({"Back", ND::Role::Back, nullptr});
    ND::Open(std::move(spec));
}

void ClosePause() {
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    void* const fn = menu ? R::FindFunction(R::ClassOf(menu), L"resume") : nullptr;
    if (!fn) return;
    const int32_t size = R::FunctionFrameSize(fn);
    std::vector<uint8_t> frame(size > 0 ? static_cast<size_t>(size) : 0, 0u);
    R::CallFunction(menu, fn, frame.empty() ? nullptr : frame.data());
}

}  // namespace

bool MenuKeyStep(Step step) {
    switch (step) {
    case Step::KeyOpen:
        ui::window_filter::SetDrillForeground(true);   // the rig's window need not have the focus
        MK::DevSkipDialog(RedOverDialog());
        PressMenuKey();
        return true;
    case Step::KeyOpened:
        if (Answered() && Await(W::IsOpen(), "the menu key in the world opened no window: '%s'", MK::DevAnswer())) Next();
        return true;
    case Step::KeyClose: PressMenuKey(); return true;
    case Step::KeyClosed:
        if (Answered() && Await(!W::IsOpen(), "the menu key left the window open: '%s'", MK::DevAnswer())) Next();
        return true;
    case Step::KeyPause:
        if (!PS::SendEscape()) {
            Finish(RV::Outcome::Invalid, "the Escape event was not found on the local player");
            return true;
        }
        g_pauseUp = true;
        Next();
        return true;
    case Step::KeyPauseShown:
        if (PM::IsPauseMenuOpen()) Next();
        return true;
    case Step::KeyUnderPause: PressMenuKey(); return true;
    case Step::KeyPauseHeld:
        if (!Answered() || !Refused(MK::kAnswerPause, "the pause menu")) return true;
        ClosePause();
        Next();
        return true;
    case Step::KeyPauseGone:
        if (PM::IsPauseMenuOpen()) return true;
        g_pauseUp = false;
        Next();
        return true;
    case Step::KeyDialog:
        OpenDialog();
        g_dialogUp = true;
        Next();
        return true;
    case Step::KeyDialogShown:
        if (ND::IsShown()) Next();
        return true;
    case Step::KeyUnderDialog: PressMenuKey(); return true;
    case Step::KeyDialogHeld:
        if (!Answered() || !Refused(MK::kAnswerDialog, "a dialog of the mod")) return true;
        ND::Close(kDialogTag);
        Next();
        return true;
    case Step::KeyDialogGone:
        if (ND::IsShown()) return true;
        g_dialogUp = false;
        MenuKeyRestore();
        UE_LOGI("host_tools_drill: %s: the menu key held", RoleName());
        Next();
        return true;
    default:
        return false;
    }
}

void MenuKeyRestore() {
    if (g_dialogUp) ND::Close(kDialogTag);
    g_dialogUp = false;
    if (g_pauseUp) ClosePause();
    g_pauseUp = false;
    ui::window_filter::SetDrillForeground(false);
    MK::DevSkipDialog(false);
}

}  // namespace coop::dev::host_tools_drill
