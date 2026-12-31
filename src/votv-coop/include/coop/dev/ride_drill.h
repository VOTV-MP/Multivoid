// coop/dev/ride_drill.h -- [dev] a prop a player rides, or its physgun holds, moves for everyone (`[dev] ride_drill=ride|beam`,
// on the host and slot 1; coop/props/ride_claim). The host lays each prop on open ground and sends slot 1 to it. ride: slot 1
// sits on a sled, a swing seat and a swivel seat in turn and drives each by its own key (the drill slides the first two, as snow would); beam: slot 1 grabs a box 15 m away
// by its physgun's own press, lifts it, holds it, and lets go. Each time its copy is still it says where, and the host's must
// have been there by the time slot 1 has let go and its row has ended: that word decides a FAIL, a bound says INVALID. The
// host says `rig: VERDICT ride PASS|FAIL|INVALID`. Reds: ride_red. MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::ride_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::ride_drill
