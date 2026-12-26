// coop/dev/kerfur_convert_drill.h -- [dev] drill of the kerfur's turn-off and turn-on (row kerfur_convert_drill,
// off|omega|gamer|col|alone). omega, gamer and col (both peers) take that kind of kerfur the host spawns once the
// join is over: the guest turns it off and presses its box, then the host does, and each turn-on must leave one
// creature under the same kerfur id, the guest's box standing when its own call returns. omega also carries a disc
// beside one of the guest's own, and ends with an Asmodena box that does not burn: the host runs its press, the box
// stands and the guest gets the game's hint. alone (the host, no guest) turns a gamer kerfur off and on. While
// armed, the box's achievement is cancelled on each peer. One line ends it:
// 'rig: VERDICT kerfur-convert PASS|FAIL|INVALID'.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::kerfur_convert_drill {

// Cache the session and register the watches. Called from the dev lanes' install every pump tick; idempotent.
// No-op when off.
void Install(coop::net::Session* session);

// Advance this peer's step. Every pump tick in a world. Game thread.
void Tick();

// The session ended: back to the first step.
void OnDisconnect();

}  // namespace coop::dev::kerfur_convert_drill
