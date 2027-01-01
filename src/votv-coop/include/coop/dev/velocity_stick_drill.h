// coop/dev/velocity_stick_drill.h -- the blade stick's drill (coop/props/velocity_stick), on every peer with the same
// velocity_stick_drill value: host, client (which goes on with a second blade taken and thrown by the game's own keys, given
// its Hit by the drill when the throw rests unstuck, and ends with the client pocketing the struck crystal), forged and join;
// all runs client, host and forged in one game. Each says `rig: VERDICT vstick PASS|FAIL|INVALID` on the host; a client that
// cannot go on says why, and the host says INVALID with it. Dev layer.
#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::dev::velocity_stick_drill {

// Per gameplay tick; a single read when the row is off.
void Tick(coop::net::Session* session);

// Back to the first step, unless the run has ended.
void OnDisconnect();

}  // namespace coop::dev::velocity_stick_drill
