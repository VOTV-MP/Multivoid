// coop/dev/settings_section_probe.h -- [dev] the measure of a Multivoid section inside the game's own settings screen.
//
// Four of the game's settings rows (a checkbox, an integer slider, a combo, a text field) sit in an expandable area of ours
// at the end of ui_settings_C's scroll box, each with a variableIndex no game switch has and a specialCase no branch reads.
// The run answers: whether the rows look like the game's (`rig: SHOT settings-section`); whether each row's own change
// handler fires, seen by a script-gate post watch filtered to our rows (`settings-probe: CHANGE <row> <value>`); whether
// the game's settingsCopy stays byte-identical (`GAME SETTINGS UNCHANGED` or `CHANGED at offset <n>`); whether Apply's
// handler fires (`settings-probe: APPLY`). The drill opens the screen through the main menu's own Settings handler, presses
// the three controls and Apply with posted mouse messages (coop/dev/posted_click), and says `rig: VERDICT settings-probe`.
// Every wait is bounded and ends INVALID naming it; a FAIL runs no later leg. The text row is not typed into: only
// `settings-probe: TEXT focus=<0|1>` after a click is logged.
// Ini settings_section_probe=1 or VOTVCOOP_DEV_SETTINGS_SECTION_PROBE=1. The red arm (settings_section_probe_red,
// VOTVCOOP_DEV_SETTINGS_SECTION_PROBE_RED) gives the checkbox a real game variableIndex: the verdict is then FAIL.
#pragma once

namespace coop::dev::settings_section_probe {

// Once per pump frame tail (menu and world alike): registers the watches, adds the section to a settings screen that has
// started, and steps the drill. A latched read when the row is off. Game thread.
void OnFrameTail();

}  // namespace coop::dev::settings_section_probe
