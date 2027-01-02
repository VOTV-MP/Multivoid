// coop/dev/money_drill.h -- [dev] what the host counts of a guest's money items (coop/items/money_counts). money_drill=<arm>
// on the host and client 1: slot 1 walks to the nearest ATM and runs its legs, the host stands what they need and judges
// each at its own event; the host says `rig: VERDICT money`, and a step bound says INVALID only. Bills: `small` the screen's
// cheapest, `work` the next, `big` the dearest; a "staged" one is written into the guest's hand, so the host never saw it.
// Run with guests' default rights. Arms: ways; restart, with the rig's rehost. What each leg does and how it is judged
// stands at the guest's script in money_drill_client.cpp.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::money_drill {

// Registers the host's watch of accepted drops, once, when the row is set. Game thread.
void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::money_drill
