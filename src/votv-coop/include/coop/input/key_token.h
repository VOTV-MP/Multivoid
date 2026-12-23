// coop/input/key_token.h -- the spelling a key row's value has: a single letter or digit as itself, any other key as its
// virtual-key number ("0x14"). The one reader and writer of it, for every row that names a key. Any thread.

#pragma once

#include <string>

namespace coop::input::key_token {

// A token as a Windows key code; `whenEmpty` for an empty token, which is a row that holds no key.
int KeyOfToken(const std::string& token, int whenEmpty = 0);

// A key code as a row spells it: a letter or digit as itself, anything else as 0x and two hex digits.
std::string TokenOfVk(int vk);

}  // namespace coop::input::key_token
