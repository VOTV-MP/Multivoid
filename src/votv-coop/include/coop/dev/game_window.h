// coop/dev/game_window.h -- [dev] the game's own top-level window, found from the game thread that created it, and a
// key pressed on it as the OS delivers a press: a keyboard message the window's queue turns into the event Slate
// routes to the focused widget, or a mouse message at a client pixel. The input seam a drill presses at when a widget
// reads the key itself (the desk atlas's OnKeyDown). Game thread.

#pragma once

#include <windows.h>

#include <string>

namespace coop::dev::game_window {

// The window the mod subclasses once it is held, else the first visible top-level window of the calling (game)
// thread with a usable client area, or null. Deterministic
// where the foreground window is not: an unattended run can have another window focused.
HWND GameWindow();

// The press of the virtual key `vk` posted to the game window, and its release. A game action that reads the key HELD
// (a use key that opens after a delay) takes the first, a wait, then the second. False without a window.
bool PostKeyDown(unsigned vk);
bool PostKeyUp(unsigned vk);

// The key-down of an auto-repeat of a held `vk`: the same message with the was-down bit. False without a window.
bool PostKeyRepeat(unsigned vk);

// A press and release of `vk`, back to back: both calls above in one pump pass. False without a window.
bool PostKeyPress(unsigned vk);

// A WM_CHAR for `c` posted to the game window: the character message the window's queue would
// have produced from a typed key. False without a window.
bool PostChar(wchar_t c);

// A mouse message (WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP) posted to the game window at client pixel (x, y), with
// `keys` as its wParam. The OS cursor is not touched: a drill uses it where the real mouse must stay untouched.
// False without a window.
bool PostMouse(unsigned msg, int x, int y, uintptr_t keys);

// A turn of the wheel by `delta` over client pixel (x, y). Unlike the other mouse messages it carries screen pixels, so the
// point is converted here. False without a window.
bool PostWheel(int x, int y, int delta);

// The virtual key of a key the game displays as `displayName` (Key_GetDisplayName: a letter, a digit, "Space Bar",
// "Enter", "Tab", "Backspace", "Escape"), 0 for one this table does not know.
unsigned VirtualKeyOf(const std::wstring& displayName);

}  // namespace coop::dev::game_window
