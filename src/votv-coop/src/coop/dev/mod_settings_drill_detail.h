// coop/dev/mod_settings_drill_detail.h -- what the mod-settings drill's files share. A private header of
// coop/dev/mod_settings_drill*.cpp (src tree, not include/).

#pragma once

#include <string>

namespace coop::dev::mod_settings_drill::detail {

inline constexpr const char* kTag = "mod-settings-drill";

// A comparison of the game's settingsCopy against its baseline: the same bytes, a difference, or no reading.
enum class Snap { Unchanged, Changed, Unread };

// The game's own settings, as the screen holds them in settingsCopy. The sections write no field of it, so Apply and a change leave
// it byte-identical; a drill takes the bytes once the sections stand and compares them after Apply.
namespace game {
bool Baseline(void* screen);
Snap Compare(void* screen, const char* at, std::string& where);
}

// The pause arm: the drill that opens the pause menu in a gameplay world, presses its Settings button, and says whether the screen
// that is shown took the sections. Once per frame tail while the arm is on. Game thread.
namespace pause {
void OnFrameTail();
}

}  // namespace coop::dev::mod_settings_drill::detail
