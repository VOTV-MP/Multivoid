// coop/dev/deck_row_drill.h -- [dev] a deck play that reaches a client before its saved row waits for the row
// (`[dev] deck_row_drill` on both; VOTVCOOP_DECK_ROW_DRILL; one client; the desk's deck powered).
//
// The HOST saves a signal by the game's own append, selects it and runs the deck's playSignal in the same tick: the play goes out
// at once, the row at the next poll of the list (interactables/signal_sync). It names the play's generation behind it. The CLIENT
// checks that the play came ahead of the row, waits for the row and says whether its deck's sound was started by that play. The
// host says `rig: VERDICT deck_row PASS` when it was, FAIL when the row is there and the deck stayed silent, INVALID when the row
// came first or a step ended on no event. Red: deck_row_wait_off=1 (client).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::deck_row_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::deck_row_drill
