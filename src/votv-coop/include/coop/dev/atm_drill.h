// coop/dev/atm_drill.h -- [dev] a client's ATM use is the host's (coop/items/atm_intent). atm_drill=<arm> on the host and
// client 1: slot 1 walks to the nearest ATM and acts; the host says `rig: VERDICT atm`. A step bound says INVALID only.
//   withdraw  two 100-point bills from the screen: run on the host, their price taken once, the screen's own debit cancelled
//             on the client, both bills stand by the ATM and its two lines are sent to slot 1 (reds atm_intent_off: it runs on the
//             client's copy alone; requester_feedback_off: the lines stay on the host).
//   deposit   the screen's first bill, which the host stands beside the stand and slot 1 takes by its own pickup (so the
//             host counts it), used on the ATM: the ATM's own deposit pays it on the host, and the host's count of that
//             bill for slot 1 falls by one (red atm_intent_off). twice and stow take theirs the same way.
//   twice     the same, asked a second time under a number of its own: paid once, counted down by one, the second refused
//             (red atm_spend_off).
//   forge     a withdrawal whose bill list is not the host's: refused for that, and no other, and heard (red
//             atm_list_check_off: it runs).
//   stow      the bill is put away in the tick it is used: agreed, told kept, nothing paid, the bill in slot 1's pockets
//             (red atm_pay_at_grant: paid).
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
