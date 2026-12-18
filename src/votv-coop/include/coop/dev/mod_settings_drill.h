// coop/dev/mod_settings_drill.h -- [dev] the drill of the mod's settings section in the game's own Settings screen.
//
// Ini mod_settings_drill=menu (VOTVCOOP_DEV_MOD_SETTINGS_DRILL), solo at the main menu, with drill_cursor on. It opens the screen through
// the main menu's own Settings handler and presses with posted mouse messages (coop/dev/posted_click), in three legs:
//   1. Change and Apply: one row of each kind (a checkbox, a float slider, a combo, a text box) is changed by a press, then Apply.
//      PASS when the config holds each new value, the row's Subscribe fired, and the game's settingsCopy stayed byte-identical.
//   2. Back discards: a row is changed and Back pressed. PASS when the ini still holds the old value, and the next open shows it.
//   3. Reset: PASS when the check, slider and combo rows read their defaults and the text row keeps what was typed.
// Every row is saved first and written back before the verdict. Says `rig: VERDICT mod-settings` and a `rig: SHOT` per section.
// mod_settings_drill_red=back: the stage writes a change through at once; leg 2 must end FAIL at the Back event with "Back left the
// changed value in the ini".
// mod_settings_drill=pause is the section in a gameplay world: the drill sends the player's Escape event, presses the pause menu's
// Settings button and says `rig: VERDICT mod-settings-pause`, PASS when the ui_settings_C the menu's switcher shows took the sections.
// mod_settings_drill=binds and binds_pause (coop/dev/mod_settings_drill_binds.cpp) are the voice keys in the game's Binds screen, `rig:
// VERDICT mod-settings-binds`; its reds must end FAIL: binds at the key event, escape (no release on Escape) at the page leaving.
// mod_settings_drill=profile (coop/dev/mod_settings_drill_profile.cpp) is the Profile section: at the main menu it waits for every
// usable skin's picture file, picks a skin from the section's list by a posted click and a name colour from its combo, presses Apply
// and judges the local body, the ini and the colour row, then picks again and presses Back; `rig: VERDICT mod-settings-profile`. Its
// red, the flag mod_settings_profile_red, makes the skin row's writer ask the local body for nothing and must end FAIL at Apply.
#pragma once

namespace coop::dev::mod_settings_drill {

// Once per pump frame tail (menu and world alike): steps the drill. A latched read when the row is off. Game thread.
void OnFrameTail();

}  // namespace coop::dev::mod_settings_drill
