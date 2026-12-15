// coop/dev/furfur_drill.h -- [dev] the Furfur haunts one player, and that player's sighting is the host's
// (`[dev] furfur_drill=seen|haunt|forged|skull|join|all` on every peer; VOTVCOOP_FURFUR_DRILL). Three players: the host, slot 1
// and slot 2, which joins later. The host runs each arm in turn (`all`: the five in this order), tells the clients its start,
// spawns the arm's fixture once slot 1's body has a pose, and says `rig: VERDICT furfur-<arm> ...` at its own lane's event or at
// a client's word (DevDrillMarker, tag kFurfur):
//   seen   -- a Furfur 6 m from slot 1 haunts it and shows, the host's own sight held: slot 1's copy shows, its own sight
//             test spots it, and the host's Furfur vanishes for slot 1's ask (red furfur_sight_off on slot 1).
//   haunt  -- the same Furfur: the host does not draw it, and slot 1's copy shows (red furfur_haunt_off on every peer).
//   forged -- a shown Furfur haunting the host; slot 1 names it in a FurfurSeen of its own: the host refuses it and its
//             Furfur stays (red furfur_sight_judge_off on the host).
//   skull  -- slot 1 drops a wend skull; the host lays it at its own feet and lights it: its ten haunt slot 1, whose
//             release put it down, not the host beside it (red furfur_burner_off on the host).
//   join   -- slot 2 joins while slot 1's Furfur shows: its copy's own `move` is refused (red furfur_copy_own_off on slot 2).
// A bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::furfur_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: nothing is kept for the next one.
void OnDisconnect();

}  // namespace coop::dev::furfur_drill
