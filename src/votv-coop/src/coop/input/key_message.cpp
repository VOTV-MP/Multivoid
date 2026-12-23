// coop/input/key_message.cpp -- see coop/input/key_message.h.

#include "coop/input/key_message.h"

#include <windows.h>

namespace coop::input::key_message {
namespace {

constexpr intptr_t kWasDown = 1 << 30;    // lParam bit 30: an auto-repeat of a key already down (always set on a release)
constexpr intptr_t kExtended = 1 << 24;   // lParam bit 24: the right Ctrl or Alt

// The key a keyboard message names. A message of Shift, Ctrl or Alt names no side and the key rows do: Shift's is in the
// scan code, Ctrl's and Alt's in the extended bit.
int KeyOf(uintptr_t wParam, intptr_t lParam) {
    if (wParam == VK_SHIFT)
        return static_cast<int>(::MapVirtualKeyW(static_cast<UINT>((lParam >> 16) & 0xFF), MAPVK_VSC_TO_VK_EX));
    if (wParam == VK_CONTROL) return (lParam & kExtended) ? VK_RCONTROL : VK_LCONTROL;
    if (wParam == VK_MENU) return (lParam & kExtended) ? VK_RMENU : VK_LMENU;
    return static_cast<int>(wParam);
}

int XButtonOf(uintptr_t wParam) { return GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2; }

}  // namespace

// The second press of a quick pair comes as a double click in place of the button-down.
Edge EdgeOf(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    switch (msg) {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if ((lParam & kWasDown) != 0) return {};
            return {KeyOf(wParam, lParam), true};
        case WM_KEYUP:
        case WM_SYSKEYUP:
            return {KeyOf(wParam, lParam), false};
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            return {VK_LBUTTON, true};
        case WM_LBUTTONUP:
            return {VK_LBUTTON, false};
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
            return {VK_RBUTTON, true};
        case WM_RBUTTONUP:
            return {VK_RBUTTON, false};
        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK:
            return {VK_MBUTTON, true};
        case WM_MBUTTONUP:
            return {VK_MBUTTON, false};
        case WM_XBUTTONDOWN:
        case WM_XBUTTONDBLCLK:
            return {XButtonOf(wParam), true};
        case WM_XBUTTONUP:
            return {XButtonOf(wParam), false};
        default:
            return {};
    }
}

bool Names(int row, int vk) {
    if (row == 0 || vk == 0) return false;
    switch (row) {
        case VK_SHIFT:   return vk == VK_LSHIFT || vk == VK_RSHIFT;
        case VK_CONTROL: return vk == VK_LCONTROL || vk == VK_RCONTROL;
        case VK_MENU:    return vk == VK_LMENU || vk == VK_RMENU;
        default:         return row == vk;
    }
}

}  // namespace coop::input::key_message
