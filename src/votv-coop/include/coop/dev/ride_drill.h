// coop/dev/ride_drill.h -- [dev] a prop a player rides, or its physgun holds, moves for everyone (`[dev] ride_drill=ride|beam|all`, on
// the host and slot 1; coop/props/ride_claim). The host lays each prop on open ground of its own, the earlier one destroyed, and sends slot 1 to it. ride: slot 1
// sits on a sled, a swing seat and a swivel seat in turn and drives each by its own key (the drill slides the first two, as snow would); beam: slot 1 grabs a box 15 m away
// by its physgun's own press, aimed at it (a beam that takes anything else says INVALID), lifts it, holds it, and lets go. Each time its copy is still it says where, and the host's must
// have been there by the time slot 1 has let go and its row has ended: that word decides a FAIL, a bound says INVALID. The
// sled is the host's first: it sits on it and gets off, and a row still claimed at the next ride pass is a FAIL at once. The
// swing seat is sat on while the host still coasts it, so its claim has to take that row over: a host_authored refusal or
// no claim sent is a FAIL at once, another refusal or a coast that had ended first INVALID. The host says `rig: VERDICT
// ride PASS|FAIL|INVALID`. all: ride's three, then beam's box, in one game. Reds: ride_red, a list; where a word can fail:
// ride (ride, all), tool and reach (beam, all), still_end (any), coast and keep (ride, all; not beam). A red goes on past a
// failed case and names them all, but a refusal over the coast (coast) and the host's claim outliving its ride (keep) end
// the run; under ride the host's own leg on the sled is left out. MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::ride_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::ride_drill
