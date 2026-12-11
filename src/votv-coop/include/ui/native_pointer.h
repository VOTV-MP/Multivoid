// ui/native_pointer.h -- where the native screens' pointer is, and whether its left button is down.
//
// The screens poll the pointer: the cursor for the hit tests, the left button for the release edge that is a click. Both
// read the OS (GetCursorPos, GetAsyncKeyState), and a window message changes neither, so a drill that must not move the
// real mouse had no way to press a control. Held, the pointer is what the game window's mouse messages say
// instead: the drill posts WM_MOUSEMOVE, WM_LBUTTONDOWN and WM_LBUTTONUP with client coordinates, the window procedure
// records them here, and the screens' own hit tests decide as for a hand. Not held, every call reads the OS as before.

#pragma once

#include <cstdint>

namespace ui::native_pointer {

// The pointer in the game window's client pixels. False with no reading: the OS gave none, or the pointer is held and no
// mouse message has arrived yet. Any thread.
bool Client(long& x, long& y);

// Whether the left button is down. Any thread.
bool LeftDown();

// A drill takes the pointer from the OS, and gives it back. Game thread.
void Hold();
void Release();
bool Held();

// The bit a drill sets in a mouse message's wParam, one the OS's key-state flags never use: a hand's own messages, which
// keep arriving while the pointer is held, never move it.
constexpr uintptr_t kInjected = 0x8000;

// Every window message, from the window procedure: records the injected mouse ones while the pointer is held.
void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam);

}  // namespace ui::native_pointer
