// coop/dev/host_tools_drill_input.h -- [dev] the hands of the Tools window drill (coop/dev/host_tools_drill): a posted click
// carried to its end, posted characters and keys, whether what was posted has been read, and a picture. Game thread only.

#pragma once

namespace coop::dev::host_tools_drill::input {

// One click on `widget` over as many ticks as it takes, asked each tick; true once it has been handled to its end. `invalid`
// is set when the click cannot be made (the drill then ends INVALID with it).
bool Press(void* widget, const char* what, const char*& invalid);

// The next Press starts afresh.
void Forget();

// Posted to the game window; false when it was not found. Type: a character each. Erase: a Backspace each, `count` of them.
// EraseAll: the caret to the end and a number box's length of Backspaces. Key: a press and release.
bool Type(const char* text);
bool Erase(int count);
bool EraseAll();
bool Key(unsigned vk);

// A key posted down and left down, one at a time, and its release. LetGo posts nothing and is true with no key down.
bool Hold(unsigned vk);
bool LetGo();

// Something posted is still waiting in the game window's queue.
bool Pending();

// Gives back what the drill holds: a key still down is released, and the pointer goes to the person at the machine.
void Release();

// A screenshot host-tools-<role>-<tab>.png.
void Shot(const char* tab, bool host);

}  // namespace coop::dev::host_tools_drill::input
