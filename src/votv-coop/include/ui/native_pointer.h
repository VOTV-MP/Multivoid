// ui/native_pointer.h -- where the native screens' pointer is.
//
// The screens read the cursor for their hit tests (the clicks themselves arrive as engine events, ue_wrap/widget_click).
// The cursor comes from the OS (GetCursorPos), which a window message does not change, so a drill that must not move the
// real mouse had no way to aim at a control. Held, the pointer is what the game window's mouse messages say
// instead: the drill posts WM_MOUSEMOVE, WM_LBUTTONDOWN and WM_LBUTTONUP with client coordinates, the window procedure
// records their position here, and the screens' own conversion reads it as for a hand. Not held, Client reads the OS.

#pragma once

#include <cstdint>

namespace ui::native_pointer {

// The pointer in the game window's client pixels. False with no reading: the OS gave none, or the pointer is held and no
// mouse message has arrived yet. Any thread.
bool Client(long& x, long& y);

// A drill takes the pointer from the OS, and gives it back. Game thread.
void Hold();
void Release();
bool Held();

// The bit a drill sets in a mouse message's wParam, one the OS's key-state flags never use: a hand's own messages, which
// keep arriving while the pointer is held, never move it.
constexpr uintptr_t kInjected = 0x8000;

// A drill's reader of every window message while the pointer is held, called before the game handles the message; one, the
// last set. Game thread.
void SetWatcher(void (*fn)(unsigned msg, uintptr_t wParam, intptr_t lParam));

// Every window message, from the window procedure: records the injected mouse ones while the pointer is held.
void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam);

}  // namespace ui::native_pointer
