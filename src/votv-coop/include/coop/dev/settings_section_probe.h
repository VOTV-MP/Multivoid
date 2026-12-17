// coop/dev/settings_section_probe.h -- [dev] the measure of a Multivoid section inside the game's own settings screen.
//
// Four of the game's settings rows (checkbox, integer slider, combo, text field) sit in an expandable area of ours at the end
// of ui_settings_C's scroll box, each with a variableIndex no game switch has and a specialCase no branch reads. The run
// answers: whether each row's own change handler fires (a script-gate post watch on our rows, `settings-probe: CHANGE`),
// whether a setter alone raises it (`settings-probe: M1 <row> ...`), whether the game's settingsCopy stays byte-identical, and
// whether Apply fires. The drill opens the screen through the main menu's own Settings handler, presses with posted mouse
// messages (coop/dev/posted_click) and says `rig: VERDICT settings-probe`. Every wait is bounded and ends INVALID naming it.
// Ini settings_section_probe=menu (VOTVCOOP_DEV_SETTINGS_SECTION_PROBE); the red arm settings_section_probe_red gives the
// checkbox a real game variableIndex, and the verdict is then FAIL.
// settings_section_probe=pause is the same section in a gameplay world: the drill sends the player's Escape event, presses the
// pause menu's Settings button (drill_cursor on) and says `rig: VERDICT settings-probe-pause`, PASS when a ui_settings_C is
// the page the menu's switcher shows and the section was built in it; the lines name its outer and whether a main menu's
// ui_menu_C holds the same one.
#pragma once

namespace coop::dev::settings_section_probe {

// Once per pump frame tail (menu and world alike): registers the watches, adds the section to a settings screen that has
// started, and steps the drill. A latched read when the row is off. Game thread.
void OnFrameTail();

}  // namespace coop::dev::settings_section_probe
