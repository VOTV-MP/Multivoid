// ui/ping_key.cpp -- see ui/ping_key.h.

#include "ui/ping_key.h"

#include "coop/comms/chat_sync.h"
#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/input/input_owner.h"
#include "ui/overlay_hotkeys.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstring>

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
        case WM_LBUTTONDOWN:
            return VK_LBUTTON;
        case WM_RBUTTONDOWN:
            return VK_RBUTTON;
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
    if (vk == 0 || vk != coop::ping::KeyVk() || !coop::chat_sync::SessionActive()) return 0;
    return vk;
}

Presses g_seen;

const char* g_said = nullptr;  // the reason of the last refusal's line; a press that asks clears it

// Counted, and said when the reason changes: a letter as the key is typed in the chat over and over. `how` stands before
// the words in the line alone.
void Refuse(const char* why, const char* how = "") {
    ++g_seen.refused;
    g_seen.why = why;
    if (g_said && std::strcmp(g_said, why) == 0) return;
    g_said = why;
    UE_LOGI("ping: key refused: %s%s", how, why);
}

// What keeps a press from pinging, or null. A surface of the game's holds modifiers and F keys too, so it is asked whole;
// the rest are the chat key's gates.
const char* Gate(int vk, ChatGate chatGate) {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::ping_gate_off);  // [dev] red
    if (s_off) return nullptr;
    if (coop::input::input_owner::InterfaceOwnsInput()) return "a game interface holds input";
    return chatGate(static_cast<unsigned>(vk), false);
}

}  // namespace


void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam, ChatGate chatGate) {
    const int vk = OwnPress(msg, wParam, lParam);
    if (vk == 0) return;
    // A key two things hold is the other one's: the voice keys are asked before the ping.
    const auto held = ui::overlay_hotkeys::FunctionOnKey(static_cast<uint16_t>(vk), 0);
    if (held != ui::overlay_hotkeys::Function::Ping) return Refuse(ui::overlay_hotkeys::Name(held), "held by ");
    if (const char* why = Gate(vk, chatGate)) return Refuse(why);
    ++g_seen.asked;
    g_said = nullptr;
    coop::ping::Ask();
}

void OnKeyTaken(unsigned msg, uintptr_t wParam, intptr_t lParam, const char* holder) {
    if (OwnPress(msg, wParam, lParam) != 0) Refuse(holder, "held by ");
}

Presses Seen() { return g_seen; }

}  // namespace ui::ping_key
