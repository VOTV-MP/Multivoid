// coop/dev/world_rules_drill.h -- [dev] DOES "RULES OF THIS WORLD" SHOW BOTH PLAYERS WHAT THE WORLD IS PLAYED UNDER?
//
// Both players of a two-player session, `world_rules_drill` on, one launch; the host's New Game starts with a rule off its
// default (new_game_rules=foodSpoilage=0). Each opens the window through the pause menu's Players page by posted clicks and
// judges it: the side's own lines, each co-op name the registry's label and each value the held one, every row of the game's
// list disabled and showing the running rule, Save and Reset gone, the changed line naming what differs, the strip under the
// list following the pointer on a co-op line and on a rule, the running rules untouched. The guest's window is then put back to
// before the host's settings came, and says that it waits. The host changes a server setting for this session with both
// windows open: its own follows, and the guest's fills again. The guest's Escape closes its window and the next one the pause
// menu; the host closes with Back. Verdict `rig: VERDICT world-rules PASS|FAIL|INVALID`: only the host says PASS, after the
// guest said it held.
// Red (`world_rules_drill_red`): load = the list is not loaded with the running rules; defaults = the changed line compares
// the running rules with themselves. Each must FAIL.

#pragma once

namespace coop::dev::world_rules_drill {

// Once per game-thread pump tick's tail. A no-op unless the row is on, and once done.
void OnFrameTail();

// `rig: READY <milestone>`: `hosting` and `peer-world-ready` drive the host, `joined` the client. Any thread (atomics only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::world_rules_drill
