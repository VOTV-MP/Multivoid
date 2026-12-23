// coop/dev/own_birth_drill.h -- [dev] what the game makes round one player alone reaches the host (the own_birth_drill row,
// VOTVCOOP_OWN_BIRTH_DRILL, the host and one client, VOTVCOOP_CAN_DIR on both; MUTATES the world).
//
// husk: the host adds roaches round its player and the client crushes one of its copies with the game's own tryCrush, which
// leaves a dead roach. forest: the client runs its pineconeSpawner_C's own tick (one roll in a hundred, on wood) until a drop
// is born. The client says FAIL itself when the birth left its queue unsent (the red own_birth_off); once it was sent, the
// host waits for the prop by its key and judges the lifespan left on it (the red own_birth_life_off leaves it none). A bound
// that passes is INVALID. A second client without the row shows in its log that the prop reached it.

#pragma once

#include <windows.h>

namespace coop::dev::own_birth_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::own_birth_drill
