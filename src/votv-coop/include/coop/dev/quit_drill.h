// coop/dev/quit_drill.h -- [dev] the game closing itself in a session (row quit_drill; coop/player/run_end_travel, RefuseQuit).
//
// Set `on` on the host and ONE client, with VOTVCOOP_CAN_DIR on both. In turn: the client runs lib_C::End with the game
// mode as its author, then QuitGame; a black wisp (wisp_bl_C) is born at the host's player and its touch called, which saves,
// pauses and quits the game; the client presses Exit and then Okay in the pause menu's dialog. The first three must be refused, with
// the player revived, the pause gone and no black screen left; the last must close the client's game.
// Red: quit_refuse_off on the client (its game closes at the first). Ends on `rig: VERDICT quit PASS|FAIL|INVALID`, said by
// the host when the client's game is gone.
#pragma once

#include <windows.h>

namespace coop::dev::quit_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::quit_drill
