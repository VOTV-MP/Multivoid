// coop/dev/pile_take_drill.h -- [dev] the drill of a take from a trash pile (`[dev] pile_take_drill=<arm>` on every peer of
// the run; VOTVCOOP_PILE_TAKE_DRILL). The host stages the piles and judges; each guest is placed beside them by the game's
// teleport and uses the game's own verbs. Every drill line begins `pile_take: <arm> ` and the run ends on
// `rig: VERDICT pile_take PASS|FAIL|INVALID -- <arm>: <why>`.
//
// hand: a take by hand reaches the guest's hand, stays, and one use tap drops it. brick, plate: the same, for a brick off a
// stack and a computer cover taken off. vacuum: two piles emptied by the vacuum's verb. last: two guests take the last bit.
// away: a give to a guest that holds something. join: a guest joins while the host empties one pile and halves another.
// broom: the host's broom stroke. alone: a host with no guest takes by the game's own body;
// plate_alone: it takes a computer cover off so.

#pragma once

namespace coop::net {
class Session;
struct PropSpawnPayload;
}  // namespace coop::net

namespace coop::dev::pile_take_drill {

// Per frame. A latched read when the row is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: both sides start over.
void OnDisconnect();

// A prop born from the wire, told from the dispatch after it was applied. A latched read when the row is off. Game thread.
void NoteWireSpawn(const coop::net::PropSpawnPayload& p, int senderSlot);

}  // namespace coop::dev::pile_take_drill
