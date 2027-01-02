// coop/dev/atm_drill.h -- [dev] a client's ATM use is the host's (coop/items/atm_intent). atm_drill=<arm> on the host and
// client 1: slot 1 walks to the nearest ATM and acts; the host says `rig: VERDICT atm`. A step bound says INVALID only.
//   withdraw  two 100-point bills from the screen: run on the host, the price taken once, the client's own debit cancelled,
//             both bills by the ATM and its two lines sent to slot 1 (reds atm_intent_off; requester_feedback_off: no lines).
//   deposit   the screen's first bill, stood by the host and taken by slot 1's own pickup, so the host counts it, used on the
//             ATM: its own deposit pays it on the host and the count falls by one (red atm_intent_off). Also for twice and stow.
//   twice     the same bill asked again under a number of its own: paid once, the second refused (red atm_spend_off).
//   forge     a withdrawal whose bill list is not the host's: refused for that alone, and heard (red atm_list_check_off).
//   stow      the bill is put away in the tick it is used: agreed, told kept, nothing paid (red atm_pay_at_grant: paid).
//   busy      two presses in one tick: one run, one refused as busy, the price taken once (red atm_busy_off).
//   short     the host's balance under the price: refused as short, no bill, the balance unchanged (red atm_short_off).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::atm_drill {

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::atm_drill
