// coop/dev/door_drill_dent.h -- the door drill's dent arms (door_drill_arm = dent | dent-swing | dent-join), run on both peers
// with door_drill_door naming the door; no walker. A dent is the host's rest pose (coop/interactables/door_dent_sync):
//   dent        The HOST has the door shut and at rest, hits it once and sends a drill marker (DevDrillMarker, the
//               ordered stream behind the DoorDentState) whose token is the two leaves' X offsets in millimetres. The
//               CLIENT, on the marker, waits for its copy to rest with no dent held, then judges its leaves against the
//               marker's: PASS within 1 cm, FAIL otherwise.
//   dent-swing  The host opens the door, closes it and hits it inside the rest edge of that close, so the dent reaches
//               a client copy still swinging, which must hold it. A copy that was at rest when the dent came is
//               INVALID, since nothing was held.
//   dent-join   The host acts as dent in the first life, whose client prints `client dent-join LIFE 1 DONE` and no verdict.
//               With the rig's rejoin the host sends the new client its own marker (kDoorDentJoin) once its snapshot is
//               sent, and the joiner judges its copy against it: `rig: VERDICT door-dent-join PASS|FAIL|INVALID`.
// Reds: door_dent_send_off (host), door_dent_pending_off (client, dent-swing), door_dent_replay_off (host, dent-join:
// the join replay sends no dent). One verdict line per client (`rig: VERDICT door-dent[-swing|-join]`); lines tagged
// [DOOR-DRILL]. Dev only; game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::door_drill_dent {

// Once per pump tick; a latched enum read when the arm is off.
void Tick(coop::net::Session* session);

// The door and the phase belong to one world.
void OnDisconnect();

}  // namespace coop::dev::door_drill_dent
