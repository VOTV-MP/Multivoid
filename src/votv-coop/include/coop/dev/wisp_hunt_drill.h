// coop/dev/wisp_hunt_drill.h -- [dev] the killer wisp's hunt (the wisp_hunt_drill row, the same value on every peer). The
// HOST makes the wisps and judges; slot 1 stands. Every peer cancels the kwispDeath achievement.
//   hunt        a wisp takes slot 1 once; slot 1 dies and lives, the wisp is gone, the host neither grabbed nor hurt
//   move_off    red: without the lane's walk the wisp does not come
//   answer_off  red: without the answer about the host, the host who stands beside slot 1 is grabbed
//   host        the pick is the host: the graph kills him and asks kwispDeath, and the wisp goes when he lives again
//   two         two wisps: one relay until slot 1 lives again; then one more is made by it: no pick of slot 1 inside its
//               protection, and one after it. That wisp is kept at its place, in sight of slot 1, until it is picked for
//   hold_off    red: with no hold on the victim, the second wisp relays too
//   protect_off red: as two, with the hold and the protection ignored from slot 1's return on
//   alone       a host with no guest: the graph's own kill, nothing answered and nothing cancelled by the lane
// `rig: VERDICT wisphunt PASS|FAIL|INVALID`, decided by events; a bound of 90 s on a wait only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::wisp_hunt_drill {

// Game thread, once per pump tick; a single latched read when off.
void Tick(coop::net::Session* session);

// Back to the first step.
void OnDisconnect();

}  // namespace coop::dev::wisp_hunt_drill
