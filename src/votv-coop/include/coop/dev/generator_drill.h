// coop/dev/generator_drill.h -- [dev] the portable generator's drill: a client's pour and switch judged by the host.
// generator_drill=1 on BOTH peers, VOTVCOOP_CAN_DIR on both, the rig's --rejoin, a fresh host world (it MUTATES it). The
// host spawns a prop_generatorP_C by the client's player once the director has walked it to the host; each leg is decided
// by the host's own count of the client's intent done or refused, and the first FAIL ends the run:
//   g1  a plain gas can in the client's hand, poured through gascanFuel: the host's fuel rises once by the copy's gain
//   g2  the client presses the switch: refused on its copy and asked; the host runs it and the copy shows it on the state
//   g3  the client empties its hand, takes a big full can the host spawned by the game's own grab and pours it; first (g3b) the
//       host drains its own copy of that can by its getFuel and the pour must be refused as an empty can, the tank unmoved
//   g4  the host switches it off and the client leaves; the host cuts the returning client's world, switches the generator
//       on, and its join replay must carry that state: the joiner's copy reads the host's switch after its first applied state
// The host says `rig: VERDICT generator PASS|FAIL|INVALID`, PASS at g4; a bound passing says INVALID. `generator: DONE on
// client` is the rig's rejoin cue. Reds (host rows): generator_judge_off (FAIL at g1), generator_carried_bound_off (FAIL at g3b),
// gascan_exact_class (FAIL at g3b, the carried can first poured), generator_join_off (FAIL at g4).

#pragma once

#include <windows.h>

namespace coop::dev::generator_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::generator_drill
