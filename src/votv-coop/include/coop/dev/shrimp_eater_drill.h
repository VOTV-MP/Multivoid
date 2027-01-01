// coop/dev/shrimp_eater_drill.h -- [dev] the Arirals' shrimp is judged when it is eaten (coop/world/shrimp_eater).
// shrimp_eater_drill=run on BOTH peers: the guest goes to the base's bed (the director) and says where it stands and
// looks; the host stays, sets the day to 13 and lays its own shrimp for four legs, each one call of the eater's `eat`,
// judged as it returns. 1: a shrimp behind the guest, the last spot on it: kept for "near". 2: a shrimp 40 m ahead of
// the guest, the last spot 150 m from both: kept for "in view". 3: a shrimp 150 m from both, out of sight: eaten, one
// empty pack on the host and on the guest. 4: the guest's own eat on its copy of a host's shrimp: refused, the copy
// stands. The host's last spot is parked on the guest between legs, so its own timer leaves the world's shrimp alone.
// The host says `rig: VERDICT shrimp-eater PASS|FAIL|INVALID`; a bound says INVALID only. Lines tagged [SHRIMP-DRILL].
// Reds: shrimp_keep_off on the host (leg 1 FAILs), shrimp_client_eats on the guest (leg 4 FAILs).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::shrimp_eater_drill {

// Game thread, once per pump tick: one latched read while the drill is off.
void Tick(coop::net::Session* s);

// The session ended: the host's shrimp goes and both halves start over.
void OnDisconnect();

}  // namespace coop::dev::shrimp_eater_drill
