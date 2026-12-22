// coop/dev/mod_settings_drill.h -- [dev] the drill of the mod's settings section in the game's own Settings screen.
// Ini mod_settings_drill=menu (VOTVCOOP_DEV_MOD_SETTINGS_DRILL), solo at the main menu, with drill_cursor on: opens the screen through
// the main menu's own Settings handler and presses with posted mouse messages (coop/dev/posted_click). Leg 1, change and Apply: one
// row of each kind (check, slider, combo, text) is changed, then Apply; PASS when the config holds each value, each Subscribe fired and
// the game's settingsCopy stayed byte-identical. Leg 2, Back: PASS when the ini keeps the old value and the next open shows it. Leg 3,
// Reset: PASS when check, slider and combo read their defaults and the text row keeps what was typed. `rig: VERDICT mod-settings`.
// mod_settings_drill_red=back writes a change through at once: leg 2 must end FAIL at the Back event.
// pause (in a world): presses the pause menu's Settings and says `rig: VERDICT mod-settings-pause`, PASS when the ui_settings_C shown
// took the sections. binds and binds_pause (mod_settings_drill_binds.cpp): the voice keys in the game's Binds screen, `rig: VERDICT
// mod-settings-binds`; the reds end FAIL: binds at the key event, escape (no release on Escape) at the page leaving.
// profile (mod_settings_drill_profile.cpp): the Profile section's skin pictures, skin and name colour picks, Apply, Reset and Back, `rig:
// VERDICT mod-settings-profile`; its red, mod_settings_profile_red, is 1 (FAIL at Apply) or 2 (FAIL at the area's header fold).
// headers (mod_settings_drill_headers.cpp): each header's prefix, text and cut, `rig: VERDICT mod-settings-headers (language <tag>)`.
// nameplates (mod_settings_drill_nameplates.cpp): the Nameplates section, `rig: VERDICT mod-settings-nameplates`.
// menuline (mod_settings_drill_menuline.cpp): multiplayer_menu_off on at the main menu, `rig: VERDICT mod-settings-menuline`.
#pragma once

namespace coop::dev::mod_settings_drill {

// Once per pump frame tail (menu and world alike): steps the drill. A latched read when the row is off. Game thread.
void OnFrameTail();

// The menuline arm's red (a probe, exempt from RULE 2): true while that arm and mod_settings_drill_red=menuline are set.
// multiplayer_menu::Init then returns at boot while the row hides the line, as it did before the row gated the line alone.
bool OldBootReturn();

// The menuline arm's second red (a probe, exempt from RULE 2): true while that arm and mod_settings_drill_red=thanks are set.
// ui::thanks_roll then keeps the roll shown under ui.hide_thanks.
bool ThanksRollKept();

}  // namespace coop::dev::mod_settings_drill
