// coop/dev/menu_key_drill.h -- [dev] WHAT DOES THE MENU KEY (F1) DO IN THE MAIN MENU?
//
// Run solo at the main menu. The drill posts the menu key as the Tools window drill does and ends on
// `rig: VERDICT menu-key PASS|FAIL|INVALID`: on the bare menu the key opens the server browser; with a dialog of ours over the
// browser it changes nothing; pressed again it closes the browser; with the game's Settings page up it opens nothing; with a
// dialog of ours over the bare menu it opens nothing. It runs with the Join a game line shown or hidden, and the PASS text
// says which. A press is judged on the main-menu pass after its answer, when an open or close of the browser it asked for has
// been performed; INVALID when a wait never ends. Red arm: `menu_key_drill_red=over_dialog` (a press goes on past a dialog of
// the mod), which must FAIL. DEV-ONLY: it posts keys into the game window, behind its own config row.

#pragma once

namespace coop::dev::menu_key_drill {

// Called once per main-menu tick with the menu (compared and read, never kept). A no-op with the row off, and once the
// verdict is said. Game thread.
void Tick(void* menu);

}  // namespace coop::dev::menu_key_drill
