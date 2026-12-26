// coop/dev/skins_screen_drill.h -- [dev] the drill of the Skins screen (ui/skins_screen), by posted clicks, one game.
//
// on, at the main menu with no session: the menu line above Help & Info and yellow; the press; every skin of the registry
// and every file of the folder has its tile, in groups; a pick and what the pane says of it; Wear refused by the body,
// which moves no mark, then taken; a rename of the worn skin from the screen; a rename made elsewhere; a file copied into
// the folder, listed once the window comes to the front; Delete of the worn skin and of a refused file; Escape.
// pause, in a hosted world: the line, the screen, Wear, Back, and the game's resume closing it.
// pictures, at the main menu: the screens in English, Russian and Chinese, each said as `rig: SHOT <name>` for the rig to
// capture (`mp.py menudrill --shot-dir`).
// The reds are coop/dev/skins_screen_red.h's. In the skins folder the drill writes under titles beginning `mvdrill_` and
// takes out those files alone, at its start too, since a run that is cut leaves them. The pick, the backup and the
// language are set back as the run ends; a saved pick that is one of the drill's is set back as the stock body. Verdict
// 'rig: VERDICT skins-screen PASS|FAIL|INVALID'.

#pragma once

#include <windows.h>

namespace coop::dev::skins_screen_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::skins_screen_drill
