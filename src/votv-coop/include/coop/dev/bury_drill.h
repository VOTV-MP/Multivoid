// coop/dev/bury_drill.h -- [dev] the host's mounds' drill (ini bury_drill, env VOTVCOOP_BURY_DRILL), on TWO peers: the host and one
// client, as `mp.py smoke --clients 1` launches them, VOTVCOOP_CAN_DIR on both and the row on both; a peer reads its role from the
// session. The verdict is one line, `rig: VERDICT bury-drill PASS|FAIL|INVALID -- <arm>: <text>`; a time bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::bury_drill {

// Game thread, once per pump tick; a latched string compare when off. Four arms, each decided at an event the lane makes, with a red
// row that must turn its verdict:
//   mound_cross  the host's next mound birth, applied on the client: the client reports its copy's class, place bits and name hash
//                at that apply; the HOST compares with its actor and says the verdict at the report. Red bury_row_place_off.
//   sweep        the client stages one extra mound at its place-index build (the announce), where nothing earlier can move it; the
//                CLIENT says the verdict when the drain-done's sweep is done: the lane's sweep queue held it at the drain-done and
//                its slot no longer holds it. A staging that moved is INVALID. Red bury_sweep_off.
//   join         the client moves one save-loaded mound 1 cm at its place-index build; at its drain-done its rows' mounds equal
//                what the host's drain owed it (count and digest), its world will hold no more once the sweep is done, it bound one
//                if it held any, and the near pass bound the moved one (not asked, and said, when the host ended its twin; INVALID
//                when the host could not read the twin); the HOST says the verdict at the report. Reds bury_drain_drop_row, bury_near_bind_off, bury_zero_bind. The host's bury_force_wait
//                (a grab row waits until the prop snapshot ends) must leave this arm and mound_cross at PASS.
//   pulled       the host buries a prop and, once the client has hidden its copy, spawns a dirthole_C on the mound; the CLIENT says
//                the verdict at the mound's end: the copy is shown, its collision on. Red bury_pulled_off.
// Other arms: dig_reveal and the join holes (bury_drill_dig.h); the use arms (bury_drill_use.h); throw_measure (no verdict) and swing_pile (bury_drill_throw.h).
void Tick(coop::net::Session* s);

// The session ended: the arm starts over for a rejoin's peers.
void OnDisconnect();

}  // namespace coop::dev::bury_drill
