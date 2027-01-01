// coop/dev/shrimp_eater_drill.h -- [dev] the Arirals' shrimp is judged when it is eaten (coop/world/shrimp_eater).
// shrimp_eater_drill=run on BOTH peers: the guest goes to the base's bed (the director) and says where it stands and
// looks; the host stays and lays its own shrimp for five legs, each one call of the eater's `eat`, made as on day 13
// for that call alone and judged as it returns. 1: a shrimp behind the guest, the last spot on it: kept for "near".
// 2: a shrimp 40 m ahead of the guest, the last spot 150 m from both: kept for "in view". 3: a shrimp 150 m from both,
// out of sight: eaten, one empty pack on the host and on the guest. 4: the guest's own eat on its copy of a host's
// shrimp: refused, the copy stands. twice: one eat of two attempts (calcRep 0 for that call): A as in leg 3 is eaten,
// B, in the guest's view, is kept. The host says `rig: VERDICT shrimp-eater PASS|FAIL|INVALID`; a bound says INVALID
// only. Lines tagged [SHRIMP-DRILL]. Reds: shrimp_keep_off on the host (near: leg 1, view: leg 2, second: leg twice
// FAILs), shrimp_client_eats on the guest (leg 4 FAILs).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::shrimp_eater_drill {

// Game thread, once per pump tick: one latched read while the drill is off.
void Tick(coop::net::Session* s);

// The session ended: the host's shrimp go and both halves start over.
void OnDisconnect();

}  // namespace coop::dev::shrimp_eater_drill
