// coop/dev/charger_drill.h -- [dev] the drill of one battery charger for two players (`[dev] charger_drill=1` on the host
// and one client; VOTVCOOP_CHARGER_DRILL). The host puts, the guest takes and puts, an overlap is forced, and the guest
// comes back while the host has put (run with a rejoin on "[CHARGER] guest: life 1 is over", the second life given
// charger_drill_life=2). Every step is a `[CHARGER]` line and it ends on `rig: VERDICT charger PASS|FAIL|INVALID`.
// Reds: charger_red.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::charger_drill {

// Open the marker lane, once. A latched flag read when off. Game thread.
void Install();

// Advance this peer's step. Every pump tick in a world; a latched flag read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the steps start over. A host whose guest left keeps its steps: it goes on to the guest's return.
void OnDisconnect();

}  // namespace coop::dev::charger_drill
