// coop/dev/vending_drill.h -- [dev] a vending machine's coins, buys and stock are the host's, a family of prop_act
// (coop/props/prop_act_vending). vending_drill=<arm> on both peers. The host stands a powered machine with one item's stock and
// price, and a pmoney_c_1 coin; slot 1 walks to the coin, takes it by its own pickup, so the host counts it, and uses it on its
// copy of the machine. Each arm says `rig: VERDICT vending` where the host's answer is applied; a bound says INVALID only.
//   coin        the grant destroys the coin and the copy's balance is the host's (red vending_grant_off: the coin stays).
//   buy         stock and balance each fall by one buy (red prop_act_state_off on the host: the copy shows neither). In coin and
//               buy the host's count of the coin falls by one with the payment.
//   staged      a coin the host never saw is refused as not counted.
//   refused     pmoney_c_16, a name the machine does not know, is refused by its own verb and stays in hand (red vending_keep_off).
//   join        after the rig's rejoin the host changes a machine the level places, once the joiner's world is cut: the joiner's
//               copy shows it when the state snapshot lands (red prop_act_snapshot_off on the host).
//   recordgate  a record the client forges of its copy, balance and price 999, is refused by the host's record gate (red
//               vending_record_gate_off: the price lands; the balance is the state kind's, the host's either way).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::vending_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// HOST: the world of the client in slot `peerSlot` was just cut for its join (coop/save/join_capture). A latched read when off.
void NoteCaptured(int peerSlot);

// A session's end: the client's walk is cancelled and its run judged afresh in the next life; a host that finished its legs keeps
// the machine for the joiner.
void OnDisconnect();

}  // namespace coop::dev::vending_drill
