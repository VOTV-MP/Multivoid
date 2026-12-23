// ui/ping_key.h -- the ping's key: which press of the game's window pings, and what refuses it. The key is the ping.key row
// (Binds screen, default B); every key pings on its press, and the press goes on to the game. The window filter's thread,
// which is the game thread.

#pragma once

#include <cstdint>

namespace ui::ping_key {

// The key the ping.key row names now, as a Windows key code; 0 = no key. Any thread.
int KeyVk();

// A message of the game's window that no earlier step took: a press of the ping's key asks coop::ping for a ping, unless a
// gate refuses it, which the log says once for the press. Never swallows.
void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam);

// A message an earlier step of the filter took for `holder`: a press of the ping's key that went there is said refused.
void OnKeyTaken(unsigned msg, uintptr_t wParam, intptr_t lParam, const char* holder);

}  // namespace ui::ping_key
