// coop/world/bury/bury_sync.h -- the bury lane's entry in the subsystem list: the host's mounds are the host's, a client's
// game mints none after its world is ready, and a mound the host holds is drained to every joining slot. This header is the
// lane's door; each concern has its own file beside it (bury_wire, bury_client). Gameplay layer (principle 7); game thread.

#pragma once

namespace coop::bury_sync {

// Every net-pump tick: closes the receive boundary's window of refusals.
void Tick();

}  // namespace coop::bury_sync
