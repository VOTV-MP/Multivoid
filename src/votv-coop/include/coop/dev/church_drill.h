// coop/dev/church_drill.h -- the angry church's drill (coop/world/church_state_sync), on every peer with the same
// church_drill value: host and join. Each says `rig: VERDICT church PASS|FAIL|INVALID` on the host. Dev layer.
#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::dev::church_drill {

// Per gameplay tick; a single read when the row is off.
void Tick(coop::net::Session* session);

// Back to the first step, unless the run has ended.
void OnDisconnect();

}  // namespace coop::dev::church_drill
