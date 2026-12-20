// ui/settings_door.h -- the one door a coop screen uses to send the player to the game's own Settings, at one of the mod's rows.
//
// The opener (ui/mod_settings/settings_opener) lives with the settings sections, and those reach the menu code that the browser
// and the Join by code window are part of; a screen that called the opener directly would make the two use each other in a circle.
// So the screens call this door, and the opener fills it in when it stands (the way ui/server_browser_page hands the browser's own
// entry points to its parts). Game thread only.

#pragma once

namespace coop::config_registry {
struct Row;   // the config row the control stands for; the door only passes it on
}

namespace ui::settings_door {

// What the settings screen's own Back calls: it opens the screen the player came from, by that screen's own open.
using BackFn = void (*)();

// The opener's entry. Installed once by ui/mod_settings.
using OpenFn = bool (*)(const coop::config_registry::Row& row, BackFn back);
void Install(OpenFn open);

// Opens the game's Settings at `row`'s control and takes `back` for the Back that follows (see ui/mod_settings/settings_opener).
// False, said, when no opener is installed, or when the opener could not open Settings.
bool OpenAt(const coop::config_registry::Row& row, BackFn back);

}  // namespace ui::settings_door
