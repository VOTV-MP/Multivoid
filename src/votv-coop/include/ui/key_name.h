// ui/key_name.h -- a key's name as the player's keyboard calls it, for a pane that shows a bound key (the ping
// key). Mouse buttons by their own names; a key with no name as its number (0x92).

#pragma once

#include <string>

namespace ui::key_name {

// `vk` a Windows virtual-key code. UTF-8, for ImGui. Any thread.
std::string Name(int vk);

}  // namespace ui::key_name
