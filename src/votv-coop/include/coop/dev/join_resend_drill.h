// coop/dev/join_resend_drill.h -- [dev] the host sends its world again to a player already in the game, and Escape on the
// cover shows the world and keeps the player in the session.
//
// Set on a client. In the game, it sends the world-ready announce a second time, as a client does after a world change, so
// the host replays its world; when the cover comes up it posts Escape and says `rig: VERDICT join-resend ...`:
//   PASS     the cover took the Escape while the host's world was still arriving, was no longer asked for, then went down,
//            the player in the session with the input the game's alone.
//   FAIL     the cover is a join's or names another step, or any part of the PASS did not hold.
//   INVALID  no second world came or it was in too early, the window never saw the key, the cover did not go down within
//            a bound, or the game's input mode or cursor cannot be read.
// It judges the cover and the session, not the world the second replay leaves. join_resend_drill=red: the cover's Cancel
// does nothing (CancelIgnored), so it must say FAIL as the Escape is taken. Off unless the row is set.

#pragma once

namespace coop::net {
class Session;
}

namespace coop::dev::join_resend_drill {

// From harness::pump::TickFrameTail, after the cover's own tick. `session` is null before boot hands it over. Game thread.
void OnFrameTail(coop::net::Session* session);

// Every readiness milestone the rig is told (coop/session/rig_ready.h); `joined` starts the drill. Any thread.
void OnMilestone(const char* milestone);

// The red arm: the cover's Cancel with no join behind it is counted and does nothing. Any thread.
bool CancelIgnored();

}  // namespace coop::dev::join_resend_drill
