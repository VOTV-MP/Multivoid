// coop/net/npc_pose_bytes.h -- [dev] the creature pose batches counted in bytes, for a drill's measure: built on the host
// (one batch a send round, the same body to every guest) and taken on a guest, each a datagram's bytes without the
// transport's own. Counted since the process began; defined with the batch (coop/net/session_npc.cpp). Any thread.

#pragma once

#include <cstdint>

namespace coop::net::npc_pose_bytes {

uint64_t Built();
uint64_t Taken();

}  // namespace coop::net::npc_pose_bytes
