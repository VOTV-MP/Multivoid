// coop/interactables/woodchipper_chip_sync.h -- a woodchipper's chipping shows and sounds on every peer.
//
// A woodchipper's intake is the host's (coop/interactables/woodchipper_gate): what falls in is eaten on the host, which
// runs chippingSnd(true) as it eats (the chip loop sound, and the timeline the chip animation reads) and
// chippingSnd(false) when it is done. A client's copy eats nothing, so it never chipped where anyone could see or hear.
// Now, on EventCue 137 and 138:
//   HOST   -- a watch after chippingSnd sends it, 137 for on and 138 for off, at the chipper. A joiner is sent 137 for each
//             chipper that is chipping at its world-ready (`chipping && active`, checkActive's own argument), since the cue
//             is an edge and the chipper's on/off state (coop/interactables/woodchipper_sync) carries no chipping.
//   CLIENT -- runs chippingSnd on its copy of the chipper at that place; a cue whose copy is not here yet waits for it,
//             and a world change drops it. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::woodchipper_chip_sync {

inline constexpr uint32_t kCueChipOn = 137;    // the chipper at x, y, z starts chipping
inline constexpr uint32_t kCueChipOff = 138;   // it stops

void Install(coop::net::Session* session);

// The watch's settling; on a client, the cues still waiting for their chipper. Game thread, once a tick.
void Tick();

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: each chipper that is chipping, to a joiner at its world-ready (coop/session/connect_replay). Game thread.
void SendJoin(int slot);

void OnDisconnect();

}  // namespace coop::woodchipper_chip_sync
