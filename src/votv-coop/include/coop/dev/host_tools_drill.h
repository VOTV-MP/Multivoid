// coop/dev/host_tools_drill.h -- [dev] DOES THE TOOLS WINDOW DO WHAT IT SHOWS, FOR THE HOST AND FOR A GUEST?
//
// Both players of a two-player session, `host_tools_drill` on, one launch, a world that is not Sandbox and whose setting
// gives a guest no cheats. Each opens the window by its own Open and drives it with posted clicks and keys; the guest
// first walks off the host. The host uses every control of every tab; it then gives the guest the cheats right and takes
// it away while the guest stands on the Events tab under a key catch, and last runs a dangerous event. Each closes its
// window by Escape and by the Close button. What the run changed (food, points, event binds, clock, snow, camera,
// readout, the ATV's trap) goes back to what was read, on every ending.
// Prints `host_tools_drill: DRAWN <tab> (<role>)` with a screenshot when a tab stands drawn. Verdict
// `rig: VERDICT host-tools PASS|FAIL|INVALID`: only the host says PASS, after the guest said it held.
// Red (`host_tools_drill_red=no_follow`): the guest's window stops following a change of right before the host takes the
// right away, and must FAIL: "the right to cheat went and the window still shows the tabs".

#pragma once

namespace coop::dev::host_tools_drill {

// Once per game-thread pump tick's tail. A no-op unless the row is on, and once done.
void OnFrameTail();

// At boot: subscribes to the `rig: READY` lines, where `hosting` names the host and `joined` the guest, when the row is on.
void Install();

}  // namespace coop::dev::host_tools_drill
