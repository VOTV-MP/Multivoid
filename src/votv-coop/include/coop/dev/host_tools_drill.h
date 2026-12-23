// coop/dev/host_tools_drill.h -- [dev] DOES THE TOOLS WINDOW DO WHAT IT SHOWS, FOR THE HOST AND FOR A GUEST?
//
// Both players of a two-player session, `host_tools_drill` on, one launch, a world that is not Sandbox and whose setting
// gives a guest no cheats. Each opens the window by its own Open and drives it with posted clicks and keys; the guest first
// walks off the host. The host: its tabs, a search that narrows and clears, Escape out of the search and Count boxes, a
// picked row's picture, the Count box, Spawn, the Sandbox switch and back, a double click that spawns at the guest, one safe
// event run and one dangerous event asked and taken back, a creature spawned, points added and taken back, Unstuck,
// Restore, a key catch that Escape ends and F8 then binds. Then it gives the guest the cheats right and takes it away: the
// guest's window gains its tabs, teleports to the host, sees only what a guest is offered, spawns, and loses the tabs
// again. At the end each closes its window by Escape, then again by the Close button, and nothing of it stays pinned.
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
