// coop/interactables/woodchipper_chip_sync.h -- a woodchipper's chipping shows and sounds on every peer.
//
// A woodchipper's intake is the host's (coop/interactables/woodchipper_gate): what falls in is eaten on the host, which
// runs chippingSnd(true) as it eats (the chip loop sound, and the timeline the chip animation reads) and
// chippingSnd(false) when it is done. A client's copy eats nothing, so it never chipped where anyone could see or hear.
// Now, on EventCue 137 and 138:
//   HOST   -- a watch after chippingSnd sends it, 137 for on and 138 for off, at the chipper.
//   CLIENT -- runs chippingSnd on its copy of the chipper at that place. Game thread.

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
void Tick();

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

}  // namespace coop::woodchipper_chip_sync
