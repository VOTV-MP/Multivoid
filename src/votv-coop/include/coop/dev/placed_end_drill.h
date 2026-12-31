// coop/dev/placed_end_drill.h -- [dev] a prop placed, taken back and placed again within one round trip keeps its items
// (`[dev] placed_end_drill` on both; VOTVCOOP_PLACED_END_DRILL; one client; a fresh host world, which it changes).
//
// The HOST stands a backpack holding two drives beside the client. The CLIENT takes it (its copy's own destroy), places it
// under the same key, takes that one back as soon as its drop went out, places it again and puts two drives in. The host's
// spawn of the first placing then meets the wait of coop/props/placed_end_wait. Once the second placing has its element and
// its contents are sent, one marker round ends the exchange, and the host judges: `rig: VERDICT placed_end PASS` when one
// prop stands under the key, its element is the client's and it holds both drives; FAIL when the second placing was
// destroyed, or the host does not hold it so; INVALID when the host's spawn never met the wait, came before the take back,
// or a step ended on no event. Red: placed_end_red=key (client): the wait keeps nothing.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::placed_end_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::placed_end_drill
