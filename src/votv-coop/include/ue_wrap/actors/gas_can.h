// ue_wrap/actors/gas_can.h -- what a gas can holds, as its instance says (prop_gascan_C and its big, full, mini and funny
// cans). Principle-7 engine-wrapper layer: no network or coop state.
//
// The can keeps its fuel in `amount` (a float). A pour from it moves min(amount, the room in the tank) out through getFuel;
// a cremator's pour into it raises it (cremator_C::pourOut writes `amount` itself). The instance's
// `amount` is the can's content now.

#pragma once

namespace ue_wrap::gas_can {

// The instance's `amount`. False when `can` is not live or its class has no such float, or the value is not finite.
// Game thread.
bool ReadAmount(void* can, float& amount);

// The can's own getFuel(currentFuel, maxFuel): it moves min(amount, maxFuel - currentFuel) out of the can, which is what a
// pour takes of it. `taken` is what it moved. False when the function does not resolve or the call did not run. Game thread.
bool CallGetFuel(void* can, float currentFuel, float maxFuel, float& taken);

// The instance's `maxFuel`, the most its tank holds (the cremator's fill clamps to it). False as ReadAmount. Game thread.
bool ReadMaxFuel(void* can, float& maxFuel);

// A write of the can's `amount` itself, for a drill's staging of a can the host holds. False as ReadAmount. Game thread.
bool WriteAmount(void* can, float amount);

}  // namespace ue_wrap::gas_can
