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
//   sweep        the client stages one extra mound before its world is announced, where the host has none; the CLIENT says the
//                verdict at the host's drain-done: the mound must be gone. Red bury_sweep_off.
//   join         the client's bound plus spawned mounds, counted and hashed by (class, place bits) at its drain-done, equal what
//                the host's drain owed it, its whole world holds no more, and a client that held save-loaded mounds bound one; the
//                HOST says the verdict at the client's report. Red bury_drain_drop_row.
//   pulled       the host buries a prop with the game's own path and, once the client holds the mound and has hidden its prop
//                copy, spawns a dirthole_C on it; the CLIENT says the verdict at its mound's end: the prop copy is shown and its
//                collision is on. Red bury_pulled_off.
void Tick(coop::net::Session* s);

// The session ended: the arm starts over for a rejoin's peers.
void OnDisconnect();

}  // namespace coop::dev::bury_drill
