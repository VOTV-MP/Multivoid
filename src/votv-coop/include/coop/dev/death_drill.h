// coop/dev/death_drill.h -- [dev] a client's death as the others see it (coop/player/local_streams,
// coop/player/players_registry). death_drill=deadbit on the host and client 1.
// deadbit: slot 1 dies by its own `kill`, which sets `dead` and leaves its health; the host must read slot 1 dead
// (Registry::LifeOf) before slot 1 says it is revived, and the host says the verdict `rig: VERDICT death`. Red:
// pose_dead_bit_off on the client (its pose carries no dead bit, so the host reads the health alone).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::death_drill {

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::death_drill
