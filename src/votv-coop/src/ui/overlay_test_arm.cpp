// ui/overlay_test_arm.cpp -- see ui/overlay_test_arm.h.
//
// The env blocks below keep their log strings exactly as written, because runs wait on them. The write that reaches
// imgui_overlay goes through its public rather than its TU-locals: SetVisible(true).

#include "ui/overlay_test_arm.h"

#include "ui/dev_menu.h"
#include "ui/imgui_overlay.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstring>

namespace ui::overlay_test_arm {

void ArmFromEnv() {
    // Autonomous screenshot test: VOTVCOOP_MENU_OPEN=1 starts the menu visible (the
    // smoke can't press its key). Win32 env read (no CRT getenv -- /W4-clean in a DLL).
    char menuEnv[8] = {};
    if (::GetEnvironmentVariableA("VOTVCOOP_MENU_OPEN", menuEnv, sizeof(menuEnv)) > 0 &&
        menuEnv[0] == '1') {
        imgui_overlay::SetVisible(true);
        UE_LOGI("imgui_overlay: VOTVCOOP_MENU_OPEN=1 -- menu starts visible (screenshot test)");
    }
    // VOTVCOOP_MENU_TAB=<Category>/<Pane> opens the menu on one pane ("Diagnostics/HUD"): the smoke
    // cannot click a pane either.
    char tabEnv[64] = {};
    if (::GetEnvironmentVariableA("VOTVCOOP_MENU_TAB", tabEnv, sizeof(tabEnv)) > 0) {
        if (char* slash = std::strchr(tabEnv, '/')) {
            *slash = 0;
            ui::dev_menu::RequestSelect(tabEnv, slash + 1);
            UE_LOGI("imgui_overlay: VOTVCOOP_MENU_TAB=%s/%s -- menu opens on that pane (screenshot test)",
                    tabEnv, slash + 1);
        }
    }
}

}  // namespace ui::overlay_test_arm
