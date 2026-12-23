// ui/ping_key.cpp -- see ui/ping_key.h.

#include "ui/ping_key.h"

#include "coop/comms/chat_sync.h"
#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/input/input_owner.h"
#include "coop/input/key_token.h"
#include "ui/overlay_hotkeys.h"
#include "ui/window_filter.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

namespace ui::ping_key {
namespace {

constexpr intptr_t kWasDown = 1 << 30;    // lParam bit 30: an auto-repeat of a key already down
constexpr intptr_t kExtended = 1 << 24;   // lParam bit 24: the right Ctrl or Alt

// The key a press message carries, 0 for any other message and for a repeat. A key-down of Shift, Ctrl or Alt names no
// side and the key rows do: Shift's is in the scan code, Ctrl's and Alt's in the extended bit.
int PressedVk(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    switch (msg) {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if ((lParam & kWasDown) != 0) return 0;
            if (wParam == VK_SHIFT)
                return static_cast<int>(::MapVirtualKeyW(static_cast<UINT>((lParam >> 16) & 0xFF), MAPVK_VSC_TO_VK_EX));
            if (wParam == VK_CONTROL) return (lParam & kExtended) ? VK_RCONTROL : VK_LCONTROL;
            if (wParam == VK_MENU) return (lParam & kExtended) ? VK_RMENU : VK_LMENU;
            return static_cast<int>(wParam);
        case WM_MBUTTONDOWN:
            return VK_MBUTTON;
        case WM_XBUTTONDOWN:
            return GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
        default:
            return 0;
    }
}

// The ping's key when this message is its press and a session runs (no line is said without one), else 0.
int OwnPress(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    const int vk = PressedVk(msg, wParam, lParam);
    if (vk == 0 || vk != KeyVk() || !coop::chat_sync::SessionActive()) return 0;
    return vk;
}

// What keeps a press from pinging, or null. A surface of the game's holds modifiers and F keys too, so it is asked whole;
// the rest are the chat key's gates.
const char* Gate(int vk) {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::ping_gate_off);  // [dev] red
    if (s_off) return nullptr;
    if (coop::input::input_owner::InterfaceOwnsInput()) return "a game interface holds input";
    return ui::window_filter::OpenGate(static_cast<unsigned>(vk), false);
}

}  // namespace

int KeyVk() {
    return coop::input::key_token::KeyOfToken(coop::config::ResolveString(coop::config_registry::rows::ping_key));
}

void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    const int vk = OwnPress(msg, wParam, lParam);
    if (vk == 0) return;
    // A key two things hold is the other one's: the voice keys are asked before the ping.
    const auto held = ui::overlay_hotkeys::FunctionOnKey(static_cast<uint16_t>(vk), 0);
    if (held != ui::overlay_hotkeys::Function::Ping) {
        UE_LOGI("ping: key refused: held by %s", ui::overlay_hotkeys::Name(held));
        return;
    }
    if (const char* why = Gate(vk)) {
        UE_LOGI("ping: key refused: %s", why);
        return;
    }
    coop::ping::Ask();
}

void OnKeyTaken(unsigned msg, uintptr_t wParam, intptr_t lParam, const char* holder) {
    if (OwnPress(msg, wParam, lParam) != 0) UE_LOGI("ping: key refused: held by %s", holder);
}

}  // namespace ui::ping_key
