// coop/props/prop_act_nest.h -- the wasp nest and the dodecahedron, as two state-only families of prop_act
// (coop/props/prop_act_families, Apply::None): the host's own game wakes them, and every peer's copy takes the result.
//
// 0.9.0n prop_waspnest_C: `hitted` (a hit, a dig) wakes it, setting `active`, its swarm cloud and buzz and a loop that mints
// waspSwarm_C actors; `enterWater` puts it out. prop_dodec_C: fire damage that adds up past a threshold runs `activate(true)`,
// which sets `isActive`, its tick (levitation, a shot timer that mints doohickeyLazer_C) and its glow. Each ran on the machine
// that did it. The host's copy is the only writer: a client's copy cancels those bodies at their PRE, and the host's POST tells the
// state engine, whose message puts the state on every copy and into a joiner's snapshot. A client's own hit wakes nothing until
// the host's authority over a client's hit is built. Game thread.

#pragma once

#include <cstdint>

namespace coop::prop_act_nest {

// The wire kinds of the two states.
inline constexpr uint8_t kNestKind = 7;
inline constexpr uint8_t kDodecKind = 8;

// What this peer has done this session, which the [dev] verb drill reads for its events. A read.
struct Counts {
    uint32_t nestCancelled = 0;    // CLIENT: a nest's own wake or soak cancelled on this copy
    uint32_t dodecCancelled = 0;   // CLIENT: a dodecahedron's own `activate` cancelled on this copy
};
Counts Read();

}  // namespace coop::prop_act_nest
