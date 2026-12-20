// coop/dev/argy_drill.h -- [dev] the shrimp ritual's spawner sets off for a client at the ritual (coop/world/argy_spawner).
// argy_drill=run on BOTH peers: once the client says it is ready, the host lays the five shrimp the spawner's tick looks
// for (pinned, so nothing rolls off its spot) and sets the hour to 0, then says so; the client walks with the director
// to the middle shrimp and says where it stands. The host then reads every input of the spawner's tick itself each
// frame -- the five shrimp on their spots, the hour, the middle shrimp not rendered on the host, the client within the
// script's 10 m of it and nearer than the host, the host itself beyond 10 m. The spawner ticks every 10 s, so the drill
// watches its tick (a post-hook on its ReceiveTick): the second tick after the inputs held is the first to start with
// them all in place, and its body is synchronous, so after it a prop_argy stands, facing the client (its yaw the look
// from the shrimp to the client plus the script's 90), or the drill FAILs. The client then says `done ok` once its copy of the
// argy stands and its own spawner ticks were refused. The host alone says `rig: VERDICT argy`; a bound only says INVALID.
// Reds: argy_spawner_off on the host leaves the spawner reading the host, beyond 10 m, so it spawns nothing (FAIL);
// argy_drill=no_row on both leaves the client's own tick unrefused (FAIL).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::argy_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::argy_drill
