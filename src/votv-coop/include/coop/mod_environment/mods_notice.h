// coop/mod_environment/mods_notice.h -- the player is told, once per set, that other mods run beside Multivoid.
//
// The line goes to the game's own hint feed when a co-op world is up: the host at `hosting`, a client at `joined`. The set last
// told is the ini row mods_told, "name version" items separated by "; ", compared as text, so the line is said again when a mod
// or a version differs, and an emptied set empties the row and says nothing. Nothing here judges a mod.

#pragma once

#include "coop/mod_environment/mod_environment.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::mods_notice {

// Subscribes to the rig_ready milestones. Boot thread, once, before any session can exist.
void Install();

// What a milestone does: at `hosting` and `joined` the census is told when it differs from the set told. Game thread.
void OnMilestone(const char* milestone);

// The set as the row keeps it.
std::string SetText(const std::vector<coop::mod_environment::OtherMod>& others);

// Says the line when `others` differs from the set last told and is not empty, and writes the row whenever it differs. True when
// the line was said. Game thread.
bool TellIfChanged(const std::vector<coop::mod_environment::OtherMod>& others);

// How many times this process said the line. For the drill. Game thread.
uint32_t SaidCount();

}  // namespace coop::mods_notice
