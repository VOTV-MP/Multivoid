// coop/dev/bulk_drill.h -- [dev] the bulk transfer's drill: every rule of the transfer, judged at its event
// (ini bulk_drill=off|1 / env VOTVCOOP_BULK_DRILL; BOTH peers, the same value, with bulk_drill_misbehave on both).
//
// The host conducts, the peers order themselves by DevDrillMarker tokens (a client's hello, the host's go for each phase, a
// client's done), and each leg ends at an event: a send handle's end, a counter the transfer keeps where it prints the
// named line (bulk_dev.h), a sink's Apply. A FAIL is said at once and no later leg runs; a bound that runs out says INVALID.
//   life 1  sizes both ways (1 B to 24 MiB, deflated and raw); a stream past its bound; boundary (a direction its type
//           refuses, a second Begin of a type, a cancel then a new stream, a chunk after a cancel); a corrupt stream; a
//           host's skipped id (the client stays); a high class ahead of a low one; a connection closing with a stream open.
//   life 2  (the rig's --rejoin, --rejoin-marker '[BULK-DRILL] CLIENT LIFE 1 DONE', --rejoin-env VOTVCOOP_BULK_DRILL_LIFE=2)
//           a stream lands; a client's skipped id ends that client (MV-H37) and its next stream never lands.
//   rig: VERDICT bulk  PASS | FAIL | INVALID. Reds (each a [dev] row): bulk_bound_off, bulk_crc_skip, bulk_priority_off,
//   bulk_disconnect_keep (host); bulk_host_malformed_leave (client); bulk_malformed_tolerate (host).

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::dev::bulk_drill {

bool IsEnabled();

// Registers the two Dev stream types: only while the row is set. Idempotent; called at every session start.
void Install(coop::net::Session* session);

// The drill's pass on either peer. A single read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the host keeps its place (the client's leaving is a leg), a client's drill is over with its process.
void OnDisconnect();

}  // namespace coop::dev::bulk_drill
