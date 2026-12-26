// coop/dev/skin_list_drill.h -- IS THE SKIN LIST WHAT THE INSTALLED PAKS HOLD? Row `skin_list_drill`: names separated by
// commas, a name to be listed and worn, `!name` one that must not be listed. At the main menu it prints the whole catalog, a
// `[SKIN-LIST]` line a skin (its name, mesh object and picture stamp), judges the names in the row's order and loads each wanted
// one's mesh and texture (client_model::CanWearSkin). It ends on `rig: VERDICT skin-list PASS -- <n> listed, <k> loaded`
// (<k>: the pak skins among the wanted names), on FAIL naming the first name that does not hold and why, or on INVALID
// when the game's asset list was not read or no pak skin was wanted. Run: `menudrill --verdict-tag skin-list` with the
// row in VOTVCOOP_SKIN_LIST_DRILL, since mp.py's --config takes no comma inside a value.
// DEV-ONLY, default off; it changes nothing.

#pragma once

namespace coop::dev::skin_list_drill {

// Once per frame pump (harness/pump): waits for the main menu's widget, then judges once. A latched read when the row is
// empty. Game thread.
void Tick();

}  // namespace coop::dev::skin_list_drill
