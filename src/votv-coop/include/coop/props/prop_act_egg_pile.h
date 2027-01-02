// coop/props/prop_act_egg_pile.h -- a guest feeds Wolfgang's egg pile: a family of prop_act (coop/props/prop_act_families)
// whose target is the pile (wolfgangEggs_C), a world actor the host's cave lays beside Wolfgang's nest.
//
// Only the host's pile has a nest to count the food, so the guest's press is cancelled on its copy and asked. The food is in
// the guest's hand, which no id of the host's names: the host reads what that hand held as the ask arrived and builds a copy
// of it for the span of the pile's own playerUsedOn (coop/player/hand_carry). The food leaves the guest's hand when the host
// answers that the pile ate it. An egg the pile throws a second later flies at the player who fed it. Game thread.

#pragma once

#include <cstdint>

namespace coop::prop_act_egg_pile {

// The nest a pile counts its food in (its `eggermaster`), or null: a guest's copy has none. Game thread.
void* NestOf(void* pile);
// The food the nest has left (its `a`, which its tick lowers), or null. Game thread.
float* FoodOf(void* nest);

// [dev] CLIENT, for the drill: the feeds asked of the host and the answers that came, in this process, and whether the last
// answer said the pile ate. Game thread.
struct DevCounts {
    uint32_t asked = 0;
    uint32_t answered = 0;
    bool ate = false;
};
DevCounts Dev();

}  // namespace coop::prop_act_egg_pile
