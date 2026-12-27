// coop/dev/quit_drill.h -- [dev] the game closing itself to end a run, in a session (coop/player/run_end_quit).
//
// Row quit_drill on the host and ONE guest, with VOTVCOOP_CAN_DIR on both.
// `endings`: the guest is caught by the creature that ends a run at a touch (NewBlueprint18_C, born on it as the main map
// makes it); then the host by the locker looker, which is moved to its camera and set to look. Each must be refused and
// answered: the player revived, the pause gone, no black screen left, and no second ending in the 5 s after. Then the guest
// presses Exit and Okay in the pause menu, which must close its game.
// `check`: the same creature is born on the guest without the mark its spawner sets, which the game answers by closing
// itself: the guest's game must close.
// Reds, quit_red on the machine that is caught: let (the first ending closes the guest's game), repeat (the creature is
// left standing and ends the run again), all (with `check`: the game's own check is refused too).
// Ends on `rig: VERDICT quit PASS|FAIL|INVALID`, said by the host.
#pragma once

#include <windows.h>

namespace coop::dev::quit_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::quit_drill
