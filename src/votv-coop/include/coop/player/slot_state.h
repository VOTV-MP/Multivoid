// coop/player/slot_state.h -- where a player of the session stands and whether they are about in the world, told the same way for this
// machine's own and for another's copy. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::slot_state {

// This machine's slot, 0xFF while it has none.
uint8_t Mine();
// Where `slot`'s body stands; false for an empty slot or a copy not placed yet.
bool PlaceOf(int slot, ue_wrap::FVector& out);
bool Lives(int slot);
// Alive, awake and in the common world: in no dream, no bed and no visited map. `out` is their place.
bool About(int slot, ue_wrap::FVector& out);

}  // namespace coop::slot_state
