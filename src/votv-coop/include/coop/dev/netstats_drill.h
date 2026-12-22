// coop/dev/netstats_drill.h -- [dev] DO THE NETWORK STATS LINES COME, CHANGE AND GO WHEN THEY SHOULD?
//
// Both players of a two-player session, `netstats_drill` on or red (env VOTVCOOP_NETSTATS_DRILL), one launch. Each peer drives the
// switch ui.netstats itself and reads ui/net_stats_panel's lines back from the engine. Every step ends on an event:
//   host    switch on while alone: nothing shows (a client already there is INVALID). The client joins: the lines appear with
//           the switch untouched, and they change after a later publish. Pause menu open: gone. Closed: back. Then it says in
//           the chat that it is done, waits for the client to leave and sees its lines go.
//   client  switch on: the lines appear and change. Pause menu open: gone. Closed: back. Switch off: gone. On again: back. Then
//           it waits for the host's done line and leaves by the pause menu's Main menu button.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::netstats_drill {

// The lines "stand" when the surface is on the viewport, each has its text (the first the ping) and each is drawn in the
// window's lower right quarter, none over another. "Gone" is no surface and native_surface::HeldCount (the chat's lines, which
// come and go with the store, not counted) back to its value before the switch went on; a dialog of ours in that count
// makes it INVALID. A state not reached within two later publishes of the
// session's once-a-second numbers (five for the first showing) is FAIL; a wait on anything else ends INVALID on a time bound.
// `red`: the panel takes no later publish once its lines stand with a ping, so the change step must FAIL. The verdict is
// `rig: VERDICT netstats PASS|FAIL|INVALID`; only the host says PASS, the client logs `[NETSTATS-DRILL] client: steps done, all
// held`. A picture of each peer's lines goes to coop-screenshots/netstats-<role>.png. The switch is given back as it was found.

// Once per game-thread pump tick, after ui::net_stats_panel::Tick. A no-op unless the row is on or red, and once done.
void Tick(const coop::net::Session* session);

// `rig: READY <milestone>`: `hosting` starts the host's steps, `joined` the client's. Any thread (atomics only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::netstats_drill
