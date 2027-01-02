// coop/dev/wasp_drill.h -- [dev] a woken wasp nest hunts the guest beside it (coop/creatures/wasp_hunt).
// wasp_drill=run on every peer (three: a second guest must be in first). The host goes to the KPP gate, 700 m off, lays a
// nest 6 m from guest 1, beyond a swarm's 3 m sting, and runs the nest's own `hitted`. It then judges on the game's events:
//   bore    the nest's loop looked twice with the guest in its 50 m and the host beyond, and a swarm was born, or FAIL.
//   came    four of the first six swarms to end came within 2 m of guest 1's body, or FAIL: a swarm wobbles at random.
//   lived   guest 1 says how long the middle one of its first three copies lived: 0.7 s short of the host's shortest is FAIL.
//   stung   guest 1 says a swarm of its own machine ran `Add Player Damage` on its own player; forty copies that came within
//           3 m of it and ended with no sting FAIL (about one in seven that fly in from 6 m stings).
// Every bound on a wait says INVALID. Reds (wasp_red, on the host): nest fails `bore`, swarm `came`, life `lived`.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::wasp_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::wasp_drill
