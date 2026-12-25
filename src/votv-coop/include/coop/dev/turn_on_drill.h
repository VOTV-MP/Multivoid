// coop/dev/turn_on_drill.h -- [dev] DOES "TURN ON" SWITCH ONLINE SERVICES ON WHERE THE PLAYER STANDS?
//
// Run on a CLIENT at the main menu (no net.role, drill_cursor on, browser_autoopen off); `turn_on_drill` arms it. The drill notes
// the file's net.online_services line, sets the row off, and runs two legs, each pressing Turn on with posted window messages.
// The browser leg: the off notice stands and the button is shown; after the press the FILE says on, the browser has asked the list
// (no answer from a master is needed) and the button is gone. The row is set off again. The code window leg: the Join by code
// window has no boxes and shows the button; after the press the file says on and the boxes are shown, in the same window. The
// line the drill found is put back before the verdict is said.
// FAIL at the first check that does not hold, on the event that decides it; INVALID when a wait passes its bound or the drill
// cannot measure. `turn_on_red=no_write` makes the press do everything but the write: the browser leg must say FAIL where the
// file still says off.
// The verdict line is `rig: VERDICT turn-on PASS|FAIL|INVALID -- <what>`.

#pragma once

namespace coop::dev::turn_on_drill {

// Once per pump frame tail. A latched read unless the row is on, and once the verdict is said. Game thread.
void OnFrameTail();

// The drill's red arm: the press writes nothing. Read by ui/services_turn_on; false with the row off.
bool PressWritesNothing();

}  // namespace coop::dev::turn_on_drill
