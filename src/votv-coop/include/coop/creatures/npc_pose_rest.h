// coop/creatures/npc_pose_rest.h -- HOST: a creature standing still costs no pose stream.
//
// The pose stream (npc_pose_host) offers the pose of each tracked creature it reads in a tick. One is due while it
// changed within kHoldMs, and otherwise for kKeepaliveMs from the first read in each new second of its own (the seconds
// are shifted by its id), so a slow host skips none. A mirror with no new pose holds its last target (npc_pose_drive),
// so a skipped tick changes nothing on a client. The poses are unreliable and the net thread sends the newest batch
// alone, so a change goes for a stretch of time and never for one tick: the pose a creature stops at arrives though a
// batch was replaced before its send or a datagram was lost. In a crowd that is read in turns a stretch can be one read;
// a stop that was lost is told again in the next second. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {
struct EntityPoseSnapshot;
}

namespace coop::npc_pose_rest {

inline constexpr uint64_t kHoldMs = 250;       // a pose goes this long after its last change
inline constexpr uint64_t kEveryMs = 1000;     // a creature at rest is told again this often
inline constexpr uint64_t kKeepaliveMs = 100;  // for this long

// Whether this tick's pose goes. The creature is its elementId.
bool Due(const coop::net::EntityPoseSnapshot& snap);

// A guest was sent this creature's spawn: its pose goes as if it had changed, for the guest has none.
void Tell(uint32_t elementId);

// Forget the creatures that are gone, once they outnumber the `tracked` ones.
void Trim(size_t tracked);

// The poses offered and due for one creature since it was first offered, for the drill.
struct Counts { uint32_t offered = 0, due = 0; };
Counts CountsOf(uint32_t elementId);

}  // namespace coop::npc_pose_rest
