// coop/dev/disc_take_drill.h -- [dev] a disc gripped before its files arrive keeps them in the pocket (`[dev] disc_take_drill` on
// both; VOTVCOOP_DISC_TAKE_DRILL; one client).
//
// The HOST stands a blank disc and names it. The CLIENT grips its copy. The host writes three rows, whose record waits on the client
// for the grip to end; the client then pockets the disc still gripped, and says how many rows its inventory's record of it holds.
// `rig: VERDICT disc_take PASS` from the host on three, FAIL on fewer, INVALID when the scene could not be made.
// Red: disc_take_red=1 (client).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::disc_take_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::disc_take_drill
