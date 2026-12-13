// coop/dev/erie_drill.h -- [dev] the living Erie is the host's (`[dev] erie_drill=mirror|feed|hit|cut|pickup|forged|join`;
// VOTVCOOP_ERIE_DRILL, on the host and the acting client). The host lays an Erie hold ahead of its player, whose begin
// play mints the living Erie, and names it to the acting client once it holds an element id. Each arm says
// `rig: VERDICT erie ...` where the answer is judged, never on a clock:
//   mirror -- the client holds the host's Erie as a mirror and no Erie of its own, and its copy stands through its own
//             fireDamage past its life (red erie_rows_off: the burn runs on the copy and ends it).
//   feed, hit, cut -- the client's director walks it to its copy and it feeds it a cheese, hits it or cuts it through
//             the copy's own body; the host says PASS when its Erie ran the act for that slot (red erie_gate_off: the
//             act runs on the copy and no ask reaches the host).
//   pickup -- the client's pick-up of its copy is cancelled and the copy stays (red erie_gate_off: it drags its copy off).
//   forged -- the client sends a hit of an Erie no element names, a hit of an Erie 40 m away and a malformed ask; the
//             host says PASS when each is refused by its own reason (red erie_reach_off: the far hit runs).
//   join   -- the late joiner (slot 2, client 1 with no drill) holds the host's Erie as a mirror and none of its own save's,
//             and feeds it (red erie_twin_keep: the joiner keeps its save's twin).
// A bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::erie_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the walk is cancelled and the run judged afresh in the next life.
void OnDisconnect();

}  // namespace coop::dev::erie_drill
