// ui/mod_settings/mod_settings_combo_width.h -- how wide a drop-down of our rows is: as wide as its widest choice, at least the
// game's own width and at most half the row. The game's slot fixes it at its own width, which cuts a longer word; the game's
// rows keep that slot. A private header of ui/mod_settings (src tree). Game thread.

#pragma once

#include "mod_settings_detail.h"

#include <vector>

namespace ui::mod_settings::detail::combo_width {

// Once for a new row, before it is attached: the drop-down leaves its canvas slot for a box on the right half of that canvas,
// which follows its content. False, with `*why`, when a widget could not be made or placed.
bool Reshape(void* combo, const char** why);

// After the drop-down's choices are known: the box is at least as wide as the widest of them.
void Fit(void* combo, const std::vector<Option>& choices);

}  // namespace ui::mod_settings::detail::combo_width
