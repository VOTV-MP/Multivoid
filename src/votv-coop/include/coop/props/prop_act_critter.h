// coop/props/prop_act_critter.h -- the critters (a family of prop_act, coop/props/prop_act_families): a duck, a llama, a dream plush, a
// motion light, an argm, a radiant argem, an unwise arir, a fillable pot, an Arg2, a three-cat figure, an AB plush and a roach nest, whose state the host keeps and whose client
// verbs the host runs. Game thread.
#pragma once

#include <cstdint>

namespace coop::prop_act_critter {

// The wire kind of the critters' state (protocol.h's state-kind list).
inline constexpr uint8_t kStateKind = 17;

}  // namespace coop::prop_act_critter
