// coop/dev/alert_drill.h -- [dev] a broken server's alert on every player's terminal (the alert_drill row, on the host and
// two clients).
//   SLOT 1 -- enters the ROOT console as a player does. Slot 2's terminal and the host's show none.
//   HOST -- once slot 1 holds the ROOT console and slot 2 is in its world: fits the desk's Server Alert module, breaks a
//           healthy server by the game's own verb and stamps its repair type 123, by which the clients know it.
// `rig: VERDICT alert`, said by each peer about its own terminal 5 s after it saw that server broken: PASS when the
// log names the server once, FAIL when it does not or names it twice. A stage that could not be set is INVALID.
// Red: alert_terminal_off (the host's and slot 2's must FAIL, slot 1's still passes).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::alert_drill {

// Game thread, once per pump tick; a single latched read when off.
void Tick(coop::net::Session* session);

// Back to the first step.
void OnDisconnect();

}  // namespace coop::dev::alert_drill
