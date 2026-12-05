// coop/world/bury/bury_client.h -- a client's end of the host's mounds: what BuryState says reaches it here, after the receive
// boundary (coop/world/bury/bury_wire) has admitted it. Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/world/bury/bury_wire.h"

#include <cstdint>

namespace coop::bury_client {

// One admitted BuryState message from the host (CLIENT).
void OnMessage(const coop::bury_wire::Message& msg);


}  // namespace coop::bury_client
