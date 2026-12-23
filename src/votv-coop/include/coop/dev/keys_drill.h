// coop/dev/keys_drill.h -- [dev] DO THE MOD'S CHANGED KEYS WORK?
//
// Ends on `rig: VERDICT keys-drill PASS|FAIL|INVALID`. The world arm runs on a hosting player in a world, in the pause
// menu's Binds screen: with cheats off the cheat menu's and the free camera's rows are not listed, and with the switch on
// they are (a picture of each). Then the chat's key is refused the server list's key in words; the cheat menu goes to K,
// takes F1 beside the server list and is refused the chat's key; the camera goes to J, the chat to Y, the screenshot to
// F9, and a key an event holds is refused. K opens and closes the Tools window, F1 does nothing, K typed into the Items
// search types, Home does nothing and J turns the camera on and off, Y opens an empty typing bar, F9 saves a picture the
// feed names, and the game's Reset puts the keys back. The menu arm runs solo at the main menu with the cheat menu on K:
// F1 opens and closes the server browser, K does nothing, and the Binds screen lists the two cheat rows only once the
// switch is on. A PASS or a FAIL is decided by what happened, a posted key that was read and left no mark among it; a wait
// past its bound says INVALID. The mod's key rows, the switch and the event binds are put back at every ending. Red arms:
// `keys_drill_red=take_always` (the menu key is taken where a press does nothing) and `rows_stay` (the cheat rows stand
// with cheats off), each of which must FAIL. DEV-ONLY: it posts keys and clicks into the game window.

#pragma once

namespace coop::dev::keys_drill {

// Once per frame tail; a latched read while the row is off. Game thread.
void OnFrameTail();

}  // namespace coop::dev::keys_drill
