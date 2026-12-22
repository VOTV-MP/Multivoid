// ui/mod_settings/mod_settings_mic_level.cpp -- see mod_settings_mic_level.h.

#include "mod_settings_mic_level.h"

#include "coop/config/config_registry.h"
#include "coop/voice/voice_chat.h"

#include <limits>

namespace ui::mod_settings::detail::mic_level {

float Read() {
    return coop::voice_chat::MicrophoneOpen() ? coop::voice_chat::MicLevelDb() : std::numeric_limits<float>::lowest();
}

bool Reads(const coop::config_registry::Row* row) {
    return row == coop::config_registry::rows::voice_mode.row || row == coop::config_registry::rows::voice_enabled.row;
}

bool Shown(ChosenFn chosen) {
    return chosen(coop::config_registry::rows::voice_mode.row) == "activation" &&
           chosen(coop::config_registry::rows::voice_enabled.row) == "1";
}

}  // namespace ui::mod_settings::detail::mic_level
