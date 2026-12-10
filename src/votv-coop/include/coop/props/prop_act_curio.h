// coop/props/prop_act_curio.h -- the curios (a family of prop_act, coop/props/prop_act_families): an obelisk, a sky piece, a water
// toy, a sauce, a varg plush and a furfur altar, whose state the host keeps and whose client verbs the host runs.
// Game thread.
#pragma once

#include <cstdint>

namespace coop::prop_act_curio {

// The wire kind of the curios' state (protocol.h's state-kind list).
inline constexpr uint8_t kStateKind = 16;

// Per frame: a CLIENT puts out a woken furfur altar's light after its flash. It reads only the few it holds.
void Tick();

namespace dev {
// CLIENT: how many times the game's own waking body ran on a copy of an obelisk the host owns (the drill's count; 0 while the
// client's cancel holds).
uint32_t LocalWakeRuns();
// CLIENT: how many times the game's own hookTension body ran on a copy of an obelisk the host owns (0 while the pull is asked).
uint32_t LocalPullRuns();
// HOST: the tension its mirror of peer `slot`'s hook, bitten into the prop `eid`, gives (the tick's own formula over the mirror's
// ends and cable); false when no such mirror stands.
bool HostCableTension(uint8_t slot, uint32_t eid, float& tension);
}  // namespace dev

}  // namespace coop::prop_act_curio
