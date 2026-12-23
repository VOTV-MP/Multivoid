// coop/dev/keys_drill_menu.cpp -- the keys drill's main-menu arm (coop/dev/keys_drill.h): solo at the main menu with the
// cheat menu on K. The script that runs its steps is in keys_drill.cpp.

#include "keys_drill_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/input/key_token.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ui/menu_key.h"
#include "ui/mod_keys.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_surface.h"
#include "ui/window_filter.h"

#include <windows.h>

#include <cstdint>

namespace coop::dev::keys_drill::detail {
namespace {

namespace CR = coop::config_registry;
namespace CF = coop::config;
namespace MK = ui::menu_key;
namespace MM = coop::multiplayer_menu;
namespace MS = ui::mod_settings;
namespace NS = ui::native_screen;
namespace OH = ui::mod_keys;
namespace BS = ui::server_browser_surface;
namespace RV = coop::rig_verdict;
namespace UM = ue_wrap::ui_menu;

uint32_t g_answerPass = 0;
bool     g_answerSeen = false;

void* BareMenu() {
    void* const menu = UM::GamemodeMenu();
    if (!menu || !MM::IsInjectedInto(menu) || ui::server_browser_native::BuildCount() == 0) return nullptr;
    return menu;
}

// The press in hand has been answered and a main-menu pass has run since, which performs an open or close of the browser.
bool MenuSettled(int answers) {
    if (MK::DevPresses() < g_presses + answers) return false;
    if (!g_answerSeen) {
        g_answerSeen = true;
        g_answerPass = MM::MenuPasses();
        return false;
    }
    return MM::MenuPasses() > g_answerPass;
}

// F1, the server list's key, with the cheat menu on K; `cheatKeyFirst` posts K before it, which is the game's here.
bool MenuPress(bool cheatKeyFirst, bool open) {
    if (!g_posted) {
        if (OH::CheatMenuVk() != 'K') return false;   // the row's change is heard a task after it was set
        g_presses = MK::DevPresses();
        g_answerSeen = false;
        if (cheatKeyFirst && !Post('K')) return false;
        if (!Post(VK_F1)) return false;
        g_posted = true;
    }
    if (MK::DevPresses() <= g_presses) {
        if (Drained()) Finish(RV::Outcome::Fail, "F1 does nothing in the main menu with the cheat menu on K");
        return false;
    }
    if (!MenuSettled(1) || !Drained()) return false;
    if (MK::DevPresses() != g_presses + 1 || BS::IsOpen() != open) {
        Finish(RV::Outcome::Fail, "%s with the cheat menu on K: %d presses answered, the last '%s', the server browser is %s",
               cheatKeyFirst ? "K then F1" : "F1", MK::DevPresses() - g_presses, MK::DevAnswer(), BS::IsOpen() ? "open" : "closed");
        return false;
    }
    UE_LOGI("%s: %s: %s", kTag, cheatKeyFirst ? "K then F1" : "F1", MK::DevAnswer());
    return true;
}

}  // namespace

bool MenuReady() {
    void* const menu = BareMenu();
    const char* dead = "";
    if (!menu || BS::IsOpen() || UM::MainPageBlocker(menu) || ui::native_surface::ModalShown() ||
        MS::Watches(&dead) != MS::WatchState::Live)
        return false;
    ui::window_filter::SetDrillForeground(true);
    SaveKeys();
    CF::ResetValue(CR::rows::ui_menu_key);
    CF::SetValue(CR::rows::cheats_menu_key, coop::input::key_token::TokenOfVk('K').c_str());
    SetCheats(false);
    MS::DevBindsCheatRowsStay(Red("rows_stay"));
    return true;
}

bool MenuOpen() { return MenuPress(false, true); }
bool MenuClose() { return MenuPress(false, false); }
bool MenuCheatKey() { return MenuPress(true, true); }

// The main menu's own Settings button: the screen is built and filled as from the pause menu.
bool OpenMainSettings() {
    if (!g_posted) {
        void* const menu = BareMenu();
        // Read once, before the click: the screen fills within the frame the click lands in.
        static int sFillStep = -1;
        if (sFillStep != g_step) {
            sFillStep = g_step;
            g_fill = MS::Seen().fill;
        }
        if (!Click(menu ? NS::DonorField(menu, L"button_Settings") : nullptr, "the main menu's Settings button")) return false;
        g_posted = true;
    }
    if (const char* failure = MS::BuildFailure()) {
        Finish(RV::Outcome::Invalid, "%s", failure);
        return false;
    }
    return MS::Built() && MS::Seen().fill > g_fill;
}
bool LeaveMainSettings() { return LeaveSettingsOf(UM::GamemodeMenu()); }
// The switch turned on with the Binds screen shut: the main menu reads the row when the screen is opened.
bool CheatsOnInMenu() {
    SetCheats(true);
    return true;
}
bool CheatRowsListed() { return CheatRowsAre(true); }
bool MenuPass() {
    Finish(RV::Outcome::Pass,
           "with the cheat menu on K, F1 opened and closed the server browser and K did nothing of ours; the cheat rows were "
           "hidden in the Binds screen with cheats off and listed with them on");
    return false;
}

}  // namespace coop::dev::keys_drill::detail
