// ui/mod_settings/mod_settings_cheats.h -- when the rows about the players' cheats stand: "Let players use cheats", "Tell
// everyone when a player uses cheats" and the Messages place "Cheats players use". They speak of a game that has cheats:
// each shows while the screen shows "Cheats" (net.cheats) on, and in a loaded Sandbox game, where the guests' cheat row
// still rules a guest's Sandbox menu with cheats off. The rule itself is ui::mod_settings::CheatRowShown (mod_settings.h),
// which the World rules window asks too. A private header of ui/mod_settings (src tree). Game thread.

#pragma once

#include "mod_settings_detail.h"

#include <cstddef>

namespace ui::mod_settings::detail::cheats_row {

// The state of a row with that rule; false for any other row. A guest sees neither "Cheats" nor the host's two among these
// rows; the Messages place is each player's own, and follows the host's switch for him.
bool State(const Entry& e, RowState& out);

// Row `index` was staged: the row under "Cheats" follows the switch before Apply.
void OnStaged(size_t index);

}  // namespace ui::mod_settings::detail::cheats_row
