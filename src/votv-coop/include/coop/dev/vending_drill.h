// coop/dev/vending_drill.h -- [dev] a vending machine's coins, buys and stock are the host's, a family of prop_act
// (coop/props/prop_act_vending) (`[dev] vending_drill=coin|buy|join|refused|recordgate|staged` on both peers;
// VOTVCOOP_VENDING_DRILL). The host spawns a machine, powers it, writes one item's stock and price and spawns a pmoney_c_1 coin;
// the client's director walks it to the coin, its player takes it by its own pickup (so the host counts it) and it uses it on the
// machine's mirror. staged -- the hand is given a coin the host never saw: refused as not counted. Each arm says
// `rig: VERDICT vending ...` where the host's answer is applied (its state comes ahead of it on the one ordered lane):
//   coin -- the grant destroys the asked coin and the copy's balance is the host's (red vending_grant_off: the host answers the coin
//   as refused, the coin stays in hand, FAIL). buy -- stock and balance each fall by one buy (red prop_act_state_off on the host: the
//   copy shows neither, FAIL). coin and buy also say FAIL when the host's count of the coin did not fall by one with the payment.
//   refused -- a held item named pmoney_c_16, a name the machine does not know, is refused by its own
//   verb and stays in hand, PASS only on that reason (red vending_keep_off). join -- after the rig's rejoin the host changes a machine
//   the level places after the joiner's world is cut, and the joiner's copy shows the change once the state snapshot lands (red
//   prop_act_snapshot_off on the host: the copy keeps the save's numbers, FAIL). recordgate -- the client forges a record of its copy
//   with a balance and a price of 999 and the host's record gate refuses it (red vending_record_gate_off: the forged price lands, FAIL;
//   the balance is the state kind's, which the host keeps either way).
// A bound only says INVALID, as does a fixture the first run measures and finds missing.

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
