// coop/world/bury/bury_sync.h -- the bury lane's entry in the subsystem list: the host's mounds are the host's, a client's
// game mints none after its world is ready, and a mound the host holds is drained to every joining slot. This header is the
// lane's door; each concern has its own file beside it (bury_wire, bury_choke, bury_hole_choke, bury_host, bury_client). Gameplay layer
// (principle 7); game thread.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_sync {

// Every net-pump tick from the load window on (idempotent): the client's choke watches on a client, the host's family, end and pull-out
// seams on a host.
void Install(coop::net::Session* session);

// Every net-pump tick: the choke's resolve and its destroys, the host's drains, the client's world check, and the receive
// boundary's window of refusals.
void Tick();

// The session's end: the choke's refused counts, the host's streamed-out count and the boundary's open window of refusals are said.
void OnDisconnect();

}  // namespace coop::bury_sync
