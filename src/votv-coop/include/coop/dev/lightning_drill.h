// coop/dev/lightning_drill.h -- a lightning bolt a Blueprint spawns reaches the clients (coop/world/weather_lightning).
// lightning_drill=run on BOTH peers: the host spawns three height analyzers (the weather's and the church's bolt), 3 s
// apart, each sure to strike, a strike its own tick spawns; slot 1 counts the strikes that appear in its world. The host says
// `rig: VERDICT lightning PASS|FAIL|INVALID`: PASS when slot 1 saw every strike the host saw; a bound only says INVALID.
// Red: lightning_hook_off (the host) leaves the FinishSpawningActor hook off. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::lightning_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::lightning_drill
