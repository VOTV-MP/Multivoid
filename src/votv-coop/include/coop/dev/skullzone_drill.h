// coop/dev/skullzone_drill.h -- the skull ritual's drill (coop/world/skullzone_sync), on every peer with the same
// skullzone_drill value: host, client and join. Each says `rig: VERDICT skullzone PASS|FAIL|INVALID` on the host. Dev layer.
#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::dev::skullzone_drill {

// Per gameplay tick; a single read when the row is off.
void Tick(coop::net::Session* session);

// Back to the first step, unless the run has ended.
void OnDisconnect();

}  // namespace coop::dev::skullzone_drill
