// coop/world/bury/bury_sync.h -- the bury lane's entry in the subsystem list: the host's mounds are the host's, a client's
// game mints none after its world is ready, and a mound the host holds is drained to every joining slot. This header is the
// lane's door; each concern has its own file beside it (bury_wire, bury_choke, bury_host, bury_client). Gameplay layer
// (principle 7); game thread.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_sync {

// The session's start, from the load window on: the client's choke and its watches, and the host's family, end and pull-out seams.
void Install(coop::net::Session* session);

// Every net-pump tick: the choke's resolve and its destroys, the host's drains, the client's world check, and the receive
// boundary's window of refusals.
void Tick();

}  // namespace coop::bury_sync
