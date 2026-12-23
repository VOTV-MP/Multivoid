// coop/dev/ping_drill.h -- [dev] DOES A PING REACH EVERY PLAYER, IS IT DRAWN WHERE IT LANDED, AND DOES ITS KEY PING ONLY
// WHEN IT SHOULD? Both players of a two-player session, `ping_drill=1` (env VOTVCOOP_PING_DRILL), one launch, turns passed
// by chat lines. Run line (mp.py): `smoke --config ping_drill=1`. The verdict is `rig: VERDICT ping PASS|FAIL|INVALID`;
// only the host says PASS. Each check is decided by the line or event it names; a time bound says INVALID.
//   wire      the client's ping reaches the host with slot 1 and comes back with slot 1; the host's reaches the client
//             with slot 0. The host says each ping is sent on the lane the ping rides, so that line with no mark is a loss.
//   refusals  asks past the wire's bound, with no number, and good inside 4.5 s: two bad points, one rate, no new mark.
//   view      the client's mark stands at its projected point (a picture a second in, coop-screenshots/ping-client.png), an
//             arrow when he looks away (ping-client-arrow.png), ripples when he looks back.
//   key       the posted key pings; under the chat bar, the laptop, the pause menu and a dialog it is refused by that
//             gate's name; with push to talk on B as that key's; on Left Alt, Right Alt does nothing and Left Alt asks.
//   ends      the client leaves with a live mark: the host's ends with cause `leave`, the client's with `session`.
// A red run adds `ping_broadcast_off`, `ping_judge_off`, `ping_leave_off`, `ping_marks_off` or `ping_gate_off`: FAIL.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::ping_drill {

// Once per game-thread pump tick, after ui::ping_marks::Tick. A no-op unless the row is on, and once done.
void Tick(coop::net::Session* session);

// `rig: READY <milestone>`: `hosting` starts the host's steps, `joined` the client's. Any thread (atomics only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::ping_drill
