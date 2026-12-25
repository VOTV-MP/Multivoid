// coop/dev/turn_on_drill.h -- [dev] DOES "TURN ON" SWITCH ONLINE SERVICES ON WHERE THE PLAYER STANDS?
//
// Run on a CLIENT at the main menu (no net.role, drill_cursor on, browser_autoopen off); `turn_on_drill` arms it. It notes the
// file's net.online_services and ui.language lines, sets the switch off and runs three legs, each pressing Turn on with posted
// window messages: the browser (after the press the FILE says on, the list was asked, the button is gone), the Join by code
// window (the boxes come up in place) and the Host this game window (its line says online services are off; after the press the
// line and button follow and a host is refused no more). Then the Host window's status box must hold its longest texts in English
// and in Russian (coop/dev/turn_on_drill_fit). The two lines are put back before the verdict.
// FAIL at the first check that does not hold, on the event that decides it; INVALID when a wait passes its bound or the drill
// cannot measure. Reds: `turn_on_red=no_write` (the press leaves the write out: the browser leg says FAIL) and `fixed_status`
// (the status box held at one height: the fit check says FAIL).
// The verdict line is `rig: VERDICT turn-on PASS|FAIL|INVALID -- <what>`.

#pragma once

namespace coop::dev::turn_on_drill {

// Once per pump frame tail. A latched read unless the row is on, and once the verdict is said. Game thread.
void OnFrameTail();

// The drill's red arms, each false with the row off. The press writes nothing (read by ui/services_turn_on); the Host window's
// status box is held at one height (read by ui/host_session_settings_build).
bool PressWritesNothing();
bool FixedStatusBox();

}  // namespace coop::dev::turn_on_drill
