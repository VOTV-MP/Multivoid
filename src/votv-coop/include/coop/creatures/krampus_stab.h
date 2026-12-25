// coop/creatures/krampus_stab.h -- the Krampus stabs whoever walked into him.
//
// The overlap stub of his stab sphere punches `stabPlayer`, the player he last hunted, whoever touched it: a guest who
// walks into him would have the host stabbed in their place, and before his first hunt nobody is. So on the host, for a
// call whose toucher is a guest's puppet or its fallen body, the puppet is `stabPlayer` for that call alone, and the kept one (null
// included) is put back after it. The game's own code then punches the body that came in, the punch on a puppet is
// refused and delivered to its owner with the stab's sound (coop/player/player_damage), and whom he hunts is left as it
// was. A guest who cannot be served yet is not hurt, and neither is the host. The delivery is player_hit's shape, made
// where the creature runs and applied by the victim's machine (coop/player/player_hit.h); the watch on a bound overlap
// stub is wisp_touch's.
//
// Any other toucher, a guest's machine, single player and a host alone leave the call as it is. Coop layer, game
// thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::krampus_stab {

// Watch the stab sphere's overlap stub, once per process; called every pump tick. Game thread.
void Install(coop::net::Session* session);

}  // namespace coop::krampus_stab
