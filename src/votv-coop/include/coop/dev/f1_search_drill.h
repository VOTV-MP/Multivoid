// coop/dev/f1_search_drill.h -- [dev] the F1 settings search: six queries a player would type, each found, clicked and landed.
//
// Armed by the row f1_search_drill=green|red_missing, on either peer or both (each runs the queries its own offered panes
// allow). The host starts at `rig: READY hosting`, a client at `joined`, a solo game at `solo-world`, and then once its
// offered panes have held still for 30 frames, so the role gates are settled. It opens the menu and, for each query:
//   types it into the search box's own buffer (ui::f1_search::Type) and waits until the filter ran for exactly that text
//   judges that the expected result is among the rows (the sub and the anchor it declared)         f1-search: FOUND <q>
//   clicks it, the call a mouse click on its row makes, and waits for the pane to be drawn (DrawnSelection)
//   judges that the anchor was drawn, flashed and in view                                          f1-search: LANDED <q>
// The queries are: "text size", "snow", "unstuck", "nickname color", "griefer" and "sleep". One whose pane this peer is not
// offered is skipped and said; none offered is INVALID. The end is `rig: VERDICT f1-search PASS|FAIL|INVALID`: PASS when
// every offered query held; FAIL at the first one that did not, naming it and the step, and no later query runs; INVALID
// when a pane never draws or nothing is offered. red_missing (developer red arm) first removes the first offered
// query's entry from the index, so that query's result is never listed and the drill ends FAIL on it.

#pragma once

namespace coop::dev::f1_search_drill {

// The row is green or red_missing. Latched on first call; a static bool load after that.
bool Armed();

// Every readiness milestone the rig is told (coop/session/rig_ready.h): hosting, joined and solo-world start the drill and
// open the menu. Any thread.
void OnMilestone(const char* milestone);

// Called at the end of ui::dev_menu::Render. A no-op unarmed, before the milestone and after the verdict. Render thread.
void Tick();

}  // namespace coop::dev::f1_search_drill
