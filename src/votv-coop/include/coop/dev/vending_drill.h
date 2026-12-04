// coop/dev/vending_drill.h -- [dev] a vending machine's coins, buys and stock are the host's (`[dev] vending_drill=coin|buy|join|
// refused|recordgate` on both peers; VOTVCOOP_VENDING_DRILL). The host spawns a machine, powers it, writes one item's stock and
// price and spawns a pmoney_c_1 coin; the client's director walks it to the coin, its hand slot takes it (hold slot, updateHold)
// and it uses it on the machine's mirror. Each arm says `rig: VERDICT vending ...` where the host's answer or state is applied:
//   coin -- the grant destroys the asked coin and the copy's balance is the grant's (red vending_grant_off). buy -- stock and
//   balance each fall by one buy (red vending_buystate_off). refused -- a held item named pmoney_c_16, a name the machine does
//   not know, is refused by its own verb and stays in hand, PASS only on that reason (red vending_keep_off). join -- after the
//   rig's rejoin the host changes a machine the level places after the joiner's world is cut, and the joiner's copy shows the
//   change at its bind (no red: the mechanism is the prop record lane's). recordgate -- the client forges a record of its copy
//   with a balance of 999 and the host's record gate refuses it (red vending_record_gate_off: the forged balance lands, FAIL).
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
