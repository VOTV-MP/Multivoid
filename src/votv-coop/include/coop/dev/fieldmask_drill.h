// coop/dev/fieldmask_drill.h -- drill: a client's record intent against the fields a lane owns (ini fieldmask_drill=off|camera|
// kerfus|drop|clientkeep / env VOTVCOOP_FIELDMASK_DRILL; the host and BOTH clients, run with the rig's --observer).
//
// camera, kerfus: the host spawns the prop and says its owned values; the first client writes every owned field of its copy
// to a value the host does not hold, and the camera's riding name, and sends its record; the host reads its copy at the
// land, the second client reads its copy at the host's re-publish, then the first client sends a record whose owned groups are
// empty and both read again. drop: the first client throws a camera held with its owned bits set, and the host's new prop must
// show them (the dropper's own record is exempt). The host says `rig: VERDICT fieldmask-camera|fieldmask-kerfus|fieldmask-drop|fieldmask-clientkeep
// PASS|FAIL|INVALID`; a client reports what it read in a chat line. Reds: fieldmask_off, fieldmask_republish_raw (camera,
// kerfus), fieldmask_mask_drop (drop), fieldmask_client_keep_off (clientkeep).
// clientkeep: on a prop_arirGun_C (no lane claims it or writes it on a client) the drill declares `fired` an every-peer field and
// `opened` a host-only one, for the process; the first client writes both bits of its copy against the host's, the host publishes its
// record, and the client's copy at the land must keep its own `fired` and take the host's `opened`. The second client takes no step.
// Files: fieldmask_drill.cpp (arm, chat, verdict, land log), _fields (the owned fields), _host and _peers (the steps).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::fieldmask_drill {

// Advance this peer's steps. Every pump tick in a world. Game thread. A latched enum read when off.
void Tick(coop::net::Session* session);

// The session ended: back to the first step.
void OnDisconnect();

}  // namespace coop::dev::fieldmask_drill
