// coop/dev/garbage_gun_drill.h -- the garbage gun's drill (coop/props/garbage_gun_sync), on both peers with
// garbage_gun_drill=fire. The host says `rig: VERDICT ggun PASS|FAIL|INVALID`. Dev layer.
#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::dev::garbage_gun_drill {

// Per gameplay tick; a single read when the row is off.
void Tick(coop::net::Session* session);

// Back to the first step, unless the run has ended.
void OnDisconnect();

}  // namespace coop::dev::garbage_gun_drill
