// coop/props/prop_act_curio.h -- the curios (a family of prop_act, coop/props/prop_act_families): an obelisk, a sky piece, a water
// toy, a sauce, a varg plush, a ritual knife and a furfur altar, whose state the host keeps and whose client verbs the host runs.
// Game thread.
#pragma once

#include <cstdint>

namespace coop::prop_act_curio {

// The wire kind of the curios' state (a kind of Ghezra/Multivoid's, clear of upstream's own).
inline constexpr uint8_t kStateKind = 201;

// Per frame: a CLIENT puts out a woken furfur altar's light after its flash. It reads only the few it holds.
void Tick();

}  // namespace coop::prop_act_curio
