// coop/dev/krampus_drill.h -- Krampus on a client (coop/creatures/npc_mirror_brain's Krampus row, coop/creatures/
// npc_world_enum's Krampus catch source). krampus_drill=<arm> on BOTH peers; the host says `rig: VERDICT krampus
// PASS|FAIL|INVALID`, a bound only INVALID.
//   copy: the host makes a Krampus 8 m from slot 1 and holds it there; slot 1 runs its copy's own stab read
//         (playeroverlap) and walks onto it, counting the punches its own copy lands on it. PASS: none (red
//         krampus_park_off on both: the copy runs its graph and stabs).
//   fire: the host makes a Krampus 12 m from slot 1 and runs its throw three times; slot 1 counts the fireballs it holds.
//         PASS: at least one came (red krampus_fireball_off on the host: no catch source, none cross).
// Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::krampus_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over, its Krampus gone.
void OnDisconnect();

}  // namespace coop::dev::krampus_drill
