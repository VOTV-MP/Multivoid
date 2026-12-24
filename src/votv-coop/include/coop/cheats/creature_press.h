// coop/cheats/creature_press.h -- a creature a player makes by his own hand: the sandbox's spawn tool or a press of the
// spawn menu. On a guest the birth is refused (coop/creatures/creature_births); this module says whether a birth was a
// player's press, asks the host for the spawn tool's, and otherwise tells the guest why nothing came. A menu's press that
// is the host's to make is cancelled before its birth (coop/cheats/menu_click).

#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"  // CallerFrame

namespace coop::cheats::creature_press {

// Whether the birth that `source` issued from `frame` is a player's press. Game thread.
bool Pressed(void* source, const ue_wrap::ufunction_hook::CallerFrame& frame);

// A guest's birth was refused; `at` is the transform it was asked with, null where that does not read. The spawn tool's
// press of a guest who holds the cheats right is asked of the host there; any other press is told why nothing came, at most
// once in 5 s; a birth nobody asked for is silent. Game thread.
void OnRefusedBirth(void* creatureClass, void* source, const ue_wrap::ufunction_hook::CallerFrame& frame,
                    const ue_wrap::FTransform* at);

}  // namespace coop::cheats::creature_press
