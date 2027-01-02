// coop/dev/own_health_drill.h -- a client's hits on a fish and a grunt count on the host's copy and on no other
// (coop/props/hit_target_prop, coop/props/prop_act_critter). own_health_drill=run on every peer, slot 2 joining last. Five
// legs, the host setting each target before slot 1 with the health the leg wants: a fish wounded, the fish killed, a grunt
// wounded, the grunt killed, a second grunt shot dead. The host reads its copy as the hit is served; slot 1 reads its own
// behind the host's line. A failed leg is noted and the next one runs, so one run can show two reds. The host says `rig:
// VERDICT own-health PASS|FAIL|INVALID`; a refused hit is FAIL only when the host's copy took no damage, and a bound only
// INVALID. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::own_health_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::own_health_drill
