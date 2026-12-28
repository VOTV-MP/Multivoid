// coop/dev/atm_drill.h -- [dev] a client's ATM use is the host's (coop/items/atm_intent). atm_drill=withdraw|deposit|twice|
// forge on the host and client 1; the host says the verdict `rig: VERDICT atm`. Slot 1 walks to the nearest ATM's stand by
// the bot director and says so; the host answers ready.
//   withdraw  the host's balance is raised by 5000 and slot 1 presses its screen's withdrawal of two 100-point bills: the
//             host must have run it and taken its price, and both bills must stand by the ATM once it is idle (red
//             atm_intent_off: it runs on the client's copy alone).
//   deposit   slot 1 holds the screen's first bill and uses it on the ATM: the host must have paid it (red atm_intent_off).
//   twice     the same, and a second ask sent at once for the one bill: paid once (red atm_spend_off: twice).
//   forge     slot 1 sends a withdrawal whose bill list is not the host's, which the host must refuse (red
//             atm_list_check_off: it runs it).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::atm_drill {

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::atm_drill
