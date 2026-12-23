// ui/mod_settings/mod_settings_cheats.h -- when the row "Let players use cheats" stands. It is a rule about a game that has
// cheats: it shows while the screen shows "Cheats" (net.cheats) on, and in a loaded Sandbox game, where it still rules a
// guest's Sandbox menu with cheats off. The rule itself is ui::mod_settings::CheatRowShown (mod_settings.h), which the
// World rules window asks too. A private header of ui/mod_settings (src tree). Game thread.

#pragma once

#include "mod_settings_detail.h"

#include <cstddef>

namespace ui::mod_settings::detail::cheats_row {

// The state of the row with that rule; false for any other row. A guest sees neither it nor "Cheats": both are the
// host's rules.
bool State(const Entry& e, RowState& out);

// Row `index` was staged: the row under "Cheats" follows the switch before Apply.
void OnStaged(size_t index);

}  // namespace ui::mod_settings::detail::cheats_row
