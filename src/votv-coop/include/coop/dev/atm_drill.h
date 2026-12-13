// coop/dev/atm_drill.h -- [dev] a client's ATM use and an award are the host's (coop/items/atm_intent,
// coop/world/award_share). atm_drill=withdraw|deposit|forge|award on the host and client 1; the host says the verdict
// `rig: VERDICT atm`. Slot 1 walks to the nearest ATM's stand by the bot director and says so; the host answers ready.
// withdraw: the host's balance is raised by 5000, slot 1 presses its screen's withdrawal of two 100-point bills, and
// once its copy's ATM is idle again the host must have run the withdrawal and taken its price (red atm_intent_off:
// the withdrawal runs on the client's copy alone). deposit: slot 1 holds the screen's first bill and uses it on the
// ATM; once the bill is spent or answered the host must have paid it (red atm_intent_off). forge: slot 1 sends a
// withdrawal whose bill list is not the host's, which the host must refuse (red atm_list_check_off: it runs it).
// award: the host names an entry that pays an award, both peers reopen it, slot 1 completes it (its pay claimed of
// the host) and then the host completes it: one pay, one duplicate refused, the balance up by the award exactly (red
// award_share_off: slot 1's pay is not claimed).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::atm_drill {

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::atm_drill
