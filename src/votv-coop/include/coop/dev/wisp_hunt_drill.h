// coop/dev/wisp_hunt_drill.h -- [dev] the killer wisp's hunt of a client (the wisp_hunt_drill row, on the host and slot 1).
//   HOST -- once slot 1 lives in the world: a killerwisp_C on the nearest NavMesh point 9 m (else 7 m) from slot 1 that
//           sees it, its first pick slot 1, the host standing beside slot 1 where it joined. Each second: the wisp's
//           place, its distances and its flags, tagged [WHUNT].
// `rig: VERDICT wisphunt`: PASS when the lane took slot 1 within a minute, the host was neither grabbed nor hurt before
// that, and the wisp was gone 10 s after. FAIL names what was not so; a stage that could not be set is INVALID.
//   SLOT 1 -- `rig: VERDICT wisphunt-prey`: PASS when its own game died, FAIL when it did not in its first 90 s.
// Reds: wisp_move_off (the wisp does not come), wisp_answer_off (it grabs the host).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::wisp_hunt_drill {

// Game thread, once per pump tick; a single latched read when off.
void Tick(coop::net::Session* session);

// Back to the first step.
void OnDisconnect();

}  // namespace coop::dev::wisp_hunt_drill
