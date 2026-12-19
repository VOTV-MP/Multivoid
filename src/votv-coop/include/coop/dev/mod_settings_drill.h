// coop/dev/mod_settings_drill.h -- [dev] the drill of the mod's settings section in the game's own Settings screen.
//
// Ini mod_settings_drill=menu (VOTVCOOP_DEV_MOD_SETTINGS_DRILL), solo at the main menu, with drill_cursor on: opens the screen through
// the main menu's own Settings handler and presses with posted mouse messages (coop/dev/posted_click). Leg 1, change and Apply: one
// row of each kind (check, slider, combo, text) is changed, then Apply; PASS when the config holds each value, each Subscribe fired and
// the game's settingsCopy stayed byte-identical. Leg 2, Back: PASS when the ini keeps the old value and the next open shows it. Leg 3,
// Reset: PASS when check, slider and combo read their defaults and the text row keeps what was typed. `rig: VERDICT mod-settings`.
// mod_settings_drill_red=back writes a change through at once: leg 2 must end FAIL at the Back event.
// pause (in a world): presses the pause menu's Settings and says `rig: VERDICT mod-settings-pause`, PASS when the ui_settings_C shown
// took the sections. binds and binds_pause (mod_settings_drill_binds.cpp): the voice keys in the game's Binds screen, `rig: VERDICT
// mod-settings-binds`; the reds end FAIL: binds at the key event, escape (no release on Escape) at the page leaving.
// profile (mod_settings_drill_profile.cpp): the Profile section at the main menu; waits for every usable skin's picture file, picks
// a skin from the list and a name colour by posted clicks, presses Apply and judges the local body, the ini and the colour row, then
// picks again and presses Back; `rig: VERDICT mod-settings-profile`. Its red, the row mod_settings_profile_red, is 1 to make the skin row
// ask the local body for nothing (FAIL at Apply) or 2 to leave the Profile area's expansion unbound (FAIL at its header fold).
#pragma once

namespace coop::dev::mod_settings_drill {

// Once per pump frame tail (menu and world alike): steps the drill. A latched read when the row is off. Game thread.
void OnFrameTail();

}  // namespace coop::dev::mod_settings_drill
