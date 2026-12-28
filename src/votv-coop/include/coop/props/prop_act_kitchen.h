// coop/props/prop_act_kitchen.h -- the kitchen machines' one public read (the lane itself is prop_act's family 24, in
// src/coop/props/prop_act_kitchen.cpp).

#pragma once

#include <cstdint>

namespace coop::prop_act_kitchen {

// HOST: the slot whose press last started `microwave` (0 the host's own), or 0xFF when none is known. For a lane that
// names who microwaved a thing (coop/creatures/furfur_haunt: who microwaved a wend skull). Game thread.
uint8_t MicrowaveStarter(void* microwave);

}  // namespace coop::prop_act_kitchen
