// coop/dev/ping_drill.h -- a ping from a client and one from the host, each shown on both peers (ping_drill=1).
// Dev layer: drives coop::ping through its drill entry and the drill chat; it changes no shipped path.
//
// CLIENT: once its world is ready, pings a point 3 m before its player (coop::ping::PingAt, the trace skipped).
// HOST: once slot 1's ping has reached it, pings a point of its own and says so. CLIENT: a settle after that word,
// reads how many pings it received and how many rings it projects. The host says `rig: VERDICT ping`: PASS when both
// peers received both pings and the client projects both rings. Red: ping_broadcast_off=1 on the host (no ping
// reaches a client). Lines tagged [PING-DRILL]. Game thread.

#pragma once

namespace coop::net {
class Session;
}

namespace coop::dev::ping_drill {

void Tick(coop::net::Session* s);
void OnDisconnect();

}  // namespace coop::dev::ping_drill
