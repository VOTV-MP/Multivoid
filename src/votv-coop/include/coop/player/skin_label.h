// coop/player/skin_label.h -- the name a player reads for a skin. A body of the game itself (a row of the shipped table with no
// pak behind it, the stock body among them) has a name in the mod's language. A skin that comes from a pak is shown by its own
// name, character for character. A player's own skin file is shown by its title, and "Own skin" while the title is not
// known; the skin file a server gives out by the title the host sent, and "their own skin" while no row names it. The id
// stays what is stored, sent, logged and typed. A list of skins puts a heading over each group (coop::skins::Group).

#pragma once

#include "coop/player/skin_registry.h"

#include <string>

namespace coop::skin_label {

// UTF-8, looked up at the call. Any thread.
std::string Of(const std::string& skin);

// The heading over a group of skins, in the mod's language. UTF-8, looked up at the call. Any thread.
const char* HeadingOf(coop::skins::Group group);

// The boot selftest (once per process): every body of the game has a name of its own, without the id's underscores and
// prefix, and a pak's name comes back unchanged. Logs `skin_label selftest: N/N PASS` or the first failing case.
bool RunSelftest();

}  // namespace coop::skin_label
