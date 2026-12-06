// coop/props/prop_act_run.h -- how a prop_act family runs a prop's own game action: the action menu's body with a player (on the
// host, the asker's body; on a client, the churn's replays run it with the local player or none), and the red that lets a client's
// verb run on its own copy unasked, and the red of the own-call legs. Shared by the chest, the churn, the vending machine, the
// rune, the nest and the crate. Gameplay layer (principle 7). Game thread.

#pragma once

#include <cstdint>

namespace coop::prop_act_run {

// The prop's `actionOptionIndex` body with `action`, `player` its player (null where the body reads none). False when the
// prop has no such function or the call did not run.
bool RunAction(void* prop, uint8_t action, void* player);

// The body of the peer in `slot` on the host, or null: the player the game's own action reads is its puppet.
void* BodyOf(uint8_t slot);

// The red of the chest and hive drill's chest arm (prop_act_hostrun_pre_off), read once: a client's PRE lets the verb run on its
// copy, so no ask reaches the host.
bool PreOff();

// The red of the verb drill's own-call legs (prop_act_client_writers_on), read once: a client's copy runs the bodies that write the
// host's states, so the drill's nest, dodecahedron and crate legs must say FAIL.
bool ClientWritersOn();

}  // namespace coop::prop_act_run
