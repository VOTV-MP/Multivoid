// coop/dev/inventory_pickup_drill.h -- dev-only: a guest pockets three things, leaves and comes back with them (env
// VOTVCOOP_INV_PICKUP_DRILL=1 on both peers, off by default; verdict tag `pickup`).
//
// The HOST spawns a crowbar, a drive holding a signal and a disc holding data beside itself and names their keys in the lobby
// chat. The CLIENT walks to each and pockets it, sets food 37 and sleep 61, walks off and prints `CLIENT LIFE DONE`. The host
// keeps what the arriving profile carries and prints `HOST HOLDS LIFE 1` (the rig's --rejoin-marker). The rejoined client must
// carry the three with the same contents, food and sleep, and none of them may also stand in a world.
// With VOTVCOOP_INV_PICKUP_DRILL_SAVE=1 the host also saves when a joiner's world comes up, the only moment a host writes
// profiles to disk (`quick` alternates a quicksave with a plain save), and prints `HOST SAVES DONE`.
// Red: VOTVCOOP_INV_PICKUP_DRILL_RED=swap on both peers -- the host expects the drive's contents in the disc, so the run must
// FAIL `the disc came back with other contents`. Nothing waits on a clock: a bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::inventory_pickup_drill {

// One step a tick with the env set, each on readiness or on the other peer's line. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::inventory_pickup_drill
