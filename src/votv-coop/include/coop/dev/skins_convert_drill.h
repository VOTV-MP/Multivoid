// coop/dev/skins_convert_drill.h -- [dev] the drill of the Skins screen's tab "Convert a model" (ui/skins_screen), by
// posted clicks, one game at the main menu with no session. The models are made by formula into a temporary folder.
//
// on: the menu line and the "+" tile to the tab; [Choose files...] answered with three files (a model, its textures'
// file, a broken one), two rows; a name and the mark; Convert, one Ready and one with its reason; Back and in again, the
// rows stand; in Settings a skin is picked and not applied, the row "Add a skin" opens the tab, Wear takes the made skin,
// and Apply back in Settings leaves it worn.
// pictures: the tab empty, with four rows (one made and chosen), and with the refused one chosen, in English, Russian and
// Chinese, each said as `rig: SHOT <name>` for the rig to capture (`mp.py menudrill --shot-dir`).
// window: Windows' own file window opened by a posted click, left standing for a photograph, closed; a posted click
// reaches the screen again.
// The reds are coop/dev/skins_convert_red.h's. The skins it makes begin `mvdrill_` and are taken out at its start and
// end; the pick, the backup and the language are set back. Verdict 'rig: VERDICT skins-convert PASS|FAIL|INVALID'.

#pragma once

#include <windows.h>

namespace coop::dev::skins_convert_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::skins_convert_drill
