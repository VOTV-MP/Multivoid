// coop/cheats/creature_press.h -- a creature a player makes by his own hand: the sandbox's spawn tool or a press of the
// spawn menu. On a guest the birth is refused (coop/creatures/creature_births); this module says whether a birth was a
// player's press and tells the guest why nothing came.

#pragma once

#include "ue_wrap/core/ufunction_hook.h"  // CallerFrame

namespace coop::cheats::creature_press {

// Whether the birth that `source` issued from `frame` is a player's press. Game thread.
bool Pressed(void* source, const ue_wrap::ufunction_hook::CallerFrame& frame);

// A guest's birth was refused: a press is told, at most once in 5 s; a birth nobody asked for is silent. Game thread.
void Refused(void* creatureClass, void* source, const ue_wrap::ufunction_hook::CallerFrame& frame);

}  // namespace coop::cheats::creature_press
