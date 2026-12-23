// ui/ping_key.h -- the ping's key: which press of the game's window pings, and what refuses it. The key is the ping.key row
// (Binds screen, default B); every key pings on its press, and the press goes on to the game. The window filter's thread,
// which is the game thread.

#pragma once

#include <cstdint>

namespace ui::ping_key {

// A message of the game's window that no earlier step took: a press of the ping's key asks coop::ping for a ping, unless a
// gate refuses it, which the log says when the reason differs from the last refusal's or a press has asked since.
// `chatGate` is the gate the chat key asks, handed in by the filter that owns it. Never swallows.
using ChatGate = const char* (*)(unsigned vk, bool ignoreForeground);
void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam, ChatGate chatGate);

// A message an earlier step of the filter took for `holder`: a press of the ping's key that went there is said refused.
void OnKeyTaken(unsigned msg, uintptr_t wParam, intptr_t lParam, const char* holder);

// For drills: the presses of the key in a running session since the process began -- those that asked for a ping, those
// refused, and the last refusal's words. Game thread.
struct Presses {
    uint32_t    asked = 0;
    uint32_t    refused = 0;
    const char* why = nullptr;
};
Presses Seen();

}  // namespace ui::ping_key
