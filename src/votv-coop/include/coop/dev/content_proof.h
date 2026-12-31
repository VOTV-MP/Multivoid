// coop/dev/content_proof.h -- [dev] the content drill's proof legs for the whiteboard (`[dev] content_drill=board|claim|cross|
// claimjoin|handoff|cap|share|hostile_wb`; VOTVCOOP_CONTENT_DRILL), run by EVERY peer with the same value.
//
// The host spawns the boards, names them to the clients, orders each step and says every verdict as `rig: VERDICT content
// PASS|FAIL|INVALID -- <why>`; a client does what the host's commands say and reports each event of its own lane as a
// DevDrillMarker, with the CRC of its board read back after the lane's five-frame settle. Every verdict is decided by an event; a
// bound says only INVALID, and a FAIL ends the drill at once. The reds are the content_*_off rows, each failing at its own event.
// Clients: board, cross, handoff, paper_stale and paper_new two; claim, cap and hostile_wb one; claimjoin one that joins while the host holds a board;
// share two, the second of which joins twice: its first join is the baseline, its rejoin runs under a fan-out. Each leg's script
// is in content_proof_host_legs.cpp.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::content_proof {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: every table of the drill starts afresh.
void OnDisconnect();

}  // namespace coop::dev::content_proof
