// coop/dev/opening_drill.h -- [dev] a drill of a guest who opens a loose order box and unwraps a burger (`[dev]
// opening_drill=1` on the host and one client; VOTVCOOP_OPENING_DRILL). Every step is an `[OPENING]` line and it ends on
// `rig: VERDICT opening PASS|FAIL|INVALID`. While it is armed, no achievement "burgerFinder" is given on either peer.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::opening_drill {

// Register the drill's watches and open the marker lane, once. A latched flag read when off. Game thread.
void Install();

// Advance this peer's step. Every pump tick in a world; a latched flag read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the steps start over.
void OnDisconnect();

}  // namespace coop::dev::opening_drill
