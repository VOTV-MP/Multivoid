// coop/input/key_message.h -- the key a window message presses or releases: the one reading of a keyboard or mouse button
// message, for everything that takes a key from the window's messages. Any thread; no state.

#pragma once

#include <cstdint>

namespace coop::input::key_message {

struct Edge {
    int  vk = 0;         // 0 for a message that presses and releases no key, and for an auto-repeat
    bool down = false;   // true for the press, false for the release
};

// The edge `msg` carries. A press or release of Shift, Ctrl or Alt names its side, as the key rows do.
Edge EdgeOf(unsigned msg, uintptr_t wParam, intptr_t lParam);

// Whether `row`, the key a row names, is the key `vk` of an edge. A row typed by hand may name Shift, Ctrl or Alt with no
// side: either side is that key.
bool Names(int row, int vk);

}  // namespace coop::input::key_message
