// coop/props/prop_act_kerfur_colour.h -- the colour of a coloured kerfur box and of the coloured Kerfus (a family of
// prop_act, coop/props/prop_act_families): the host keeps it, and a guest's pick is asked of the host. Game thread.
#pragma once

#include <cstdint>

namespace coop::prop_act_kerfur_colour {

// The wire kind of the colour (protocol.h's state-kind list): three floats, hue, saturation and value.
inline constexpr uint8_t kStateKind = 22;

}  // namespace coop::prop_act_kerfur_colour
