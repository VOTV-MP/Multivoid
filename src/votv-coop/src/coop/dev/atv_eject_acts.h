// coop/dev/atv_eject_acts.h -- what the ATV eject drill (coop/dev/atv_eject_drill) does to an ATV through the game's own
// bodies, and the wheel props it counts. [dev] Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::dev::atv_eject_acts {

// getTire(wheel), then damageWheel(wheel, more than any durability, that component): the body's own ejectWheel follows.
// False with the reason when a call does not run.
bool KnockOff(void* actor, int32_t wheel, std::string* why);

// ATV_C::actionOptionIndex with the spare's option, as the radial calls it.
bool TakeSpare(void* player, void* actor);

// ATV_C::putTire with the wheel `held` in this player's hand, its durability set first, so the socket it goes into is known
// by that value.
bool FitHeld(void* actor, void* held, int32_t wheel, float durability);

// The wheels lying in this peer's world; one in a hand is none.
int WheelProps();

}  // namespace coop::dev::atv_eject_acts
