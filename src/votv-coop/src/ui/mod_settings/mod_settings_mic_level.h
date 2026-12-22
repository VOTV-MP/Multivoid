// ui/mod_settings/mod_settings_mic_level.h -- what the Voice chat section's meter row reads (its line in
// mod_settings_rows.inc): the microphone's level, and whether the row stands. A private header of ui/mod_settings (src tree).
// Game thread.

#pragma once

#include "mod_settings_detail.h"

namespace ui::mod_settings::detail::mic_level {

// The level in dB as the capture thread last wrote it. With no microphone open it is below every range, so the row shows its
// low end: a settings page opens no microphone of its own.
float Read();
// Whether the rule below reads `row`: a change to any other row leaves the meter's row as it stands.
bool Reads(const coop::config_registry::Row* row);
// Talk mode is Open mic and voice is on, each by what `chosen` says the screen holds for its config row.
bool Shown(ChosenFn chosen);

}  // namespace ui::mod_settings::detail::mic_level
