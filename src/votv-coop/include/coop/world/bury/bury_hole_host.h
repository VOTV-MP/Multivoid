// coop/world/bury/bury_hole_host.h -- the host's end of the holes: what a client's BuryAsk says reaches it here, after the receive
// boundary (coop/world/bury/bury_wire) has admitted it. The host counts what it hears; the judge is the lane's next commit.
// Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/world/bury/bury_wire.h"

#include <cstdint>

namespace coop::bury_hole_host {

// One admitted BuryAsk from client slot `slot` (HOST).
void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask);

}  // namespace coop::bury_hole_host
