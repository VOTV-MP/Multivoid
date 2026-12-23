// ui/menu_key.cpp -- see ui/menu_key.h.

#include "ui/menu_key.h"

#include "coop/input/input_owner.h"
#include "coop/session/join_progress.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/chat/chat_bar.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/imgui_overlay.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_surface.h"
#include "ui/overlay_hotkeys.h"
#include "ui/pause_menu_state.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_surface.h"

#include <windows.h>

namespace ui::menu_key {
namespace {

namespace HT = ui::host_tools::window;
namespace WI = ue_wrap::world_identity;

constexpr intptr_t kWasDown = 1 << 30;   // lParam bit 30: the key was already down (an auto-repeat)

int         g_presses = 0;      // answered, game thread
const char* g_answer = "";      // the last answer
bool        g_skipDialog = false;

// F1 with no world in play: from the bare main menu only, through the door the Join a game line uses
// (ui/server_browser_surface), so what keeps that line away keeps F1 away, except the player's setting that hides it.
const char* MainMenu() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu) return "nothing: no menu stands yet";
    if (!coop::multiplayer_menu::IsInjectedInto(menu)) return "nothing: not the main menu, or our part of it is not in yet";
    if (coop::join_progress::Active()) return "nothing: a join is in progress";
    if (const char* blocker = ue_wrap::ui_menu::MainPageBlocker(menu)) {
        UE_LOGI("menu_key: the main menu is not bare: %s", blocker);
        return "nothing: the main menu is not bare";
    }
    ui::server_browser_surface::Open();
    return "the server browser opened";
}

// What F1 does with no window of ours to close, in words for the log.
const char* Outside() {
    if (!g_skipDialog && (ui::native_surface::ModalShown() || coop::input::input_owner::CoverUp() ||
                          ui::imgui_overlay::HoldsInput()))   // the developer menu is a window of the mod too
        return kAnswerDialog;
    if (ui::pause_menu_state::IsPauseMenuOpen()) return kAnswerPause;
    switch (WI::CurrentWorldKind()) {
    case WI::WorldKind::Gameplay:
        HT::Open();
        return HT::IsOpen() ? "the Tools window opened" : "nothing: the Tools window did not open";
    case WI::WorldKind::Other:
        return MainMenu();
    default:
        return "nothing: the world is not known yet";
    }
}

void Say(const char* answer) {
    ++g_presses;
    g_answer = answer;
    UE_LOGI("menu_key: F1 -- %s", answer);
}

}  // namespace

bool OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam, bool ignoreForeground) {
    constexpr unsigned kVk = ui::overlay_hotkeys::kMenuVk;
    if (msg != WM_KEYDOWN || wParam != kVk) return false;
    namespace IO = coop::input::input_owner;
    if (!HT::IsOpen() && !(ignoreForeground ? IO::KeyFreeOfTextOwner(kVk) : IO::MayTakeKey(kVk))) return false;
    if ((lParam & kWasDown) == 0) ue_wrap::game_thread::Post([] { Judge(); });
    return true;
}

void Judge() {
    if (HT::IsOpen()) {
        HT::Close("F1");
        Say("the Tools window closed");
        return;
    }
    if (ui::server_browser_surface::IsOpen()) {
        if (!g_skipDialog && ui::native_surface::ModalShown()) {   // a password box or a notice over the browser: it is answered first
            Say(kAnswerDialog);
            return;
        }
        ui::server_browser_native::Close();
        Say("the server browser closed");
        return;
    }
    if (ui::chat_bar::IsOpen()) {
        // The bar's surface goes in a task posted before this one, so what stands now is judged after it.
        ui::chat_bar::Close();
        ue_wrap::game_thread::Post([] { Judge(); });
        return;
    }
    Say(Outside());
}

int DevPresses() { return g_presses; }
const char* DevAnswer() { return g_answer; }
void DevSkipDialog(bool on) { g_skipDialog = on; }

}  // namespace ui::menu_key
