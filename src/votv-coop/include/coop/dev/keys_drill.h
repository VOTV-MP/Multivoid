// coop/dev/keys_drill.h -- [dev] DO THE MOD'S CHANGED KEYS WORK?
//
// Ends on `rig: VERDICT keys-drill PASS|FAIL|INVALID`. The world arm runs on a hosting player in a world: in the pause menu's
// Binds screen the three rows show T, F1 and F12; the menu key given to the chat is refused in words; the Tools window goes to
// K, the chat to Y and the screenshot to F9, and a key an event holds is refused. Then K opens and closes the Tools window, F1
// does nothing, K typed into the Items search types, Y opens an empty typing bar, F9 saves a picture the feed names, and the
// game's Reset puts the three keys back. The menu arm runs solo at the main menu: with the menu key on K, K opens and closes
// the server browser and F1 does nothing. A PASS or a FAIL is decided by what happened, a posted key that was
// read and left no mark among it; a wait past its bound says INVALID.
// The mod's key rows and the event binds are put back at every ending. Red arm: `keys_drill_red=take_always` (the menu key is
// taken where a press does nothing), which must FAIL. DEV-ONLY: it posts keys and clicks into the game window.

#pragma once

namespace coop::dev::keys_drill {

// Once per frame tail; a latched read while the row is off. Game thread.
void OnFrameTail();

}  // namespace coop::dev::keys_drill
