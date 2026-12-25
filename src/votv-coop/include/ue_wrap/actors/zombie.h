// ue_wrap/actors/zombie.h -- engine access for the zombie family: npc_zombie_C and the Blueprint classes below it.
// What a client needs for its mirror of one, whose own Blueprint graph is refused: the animation blueprint its
// BeginPlay keeps (written by ue_wrap/actors/creature_body), and the hit feedback the class's addDamage plays.
// Engine-wrapper layer (principle 7): reflected reads, writes and calls, with no gameplay, network or coop state. Game
// thread. Implementation: src/ue_wrap/actors/zombie.cpp.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::zombie {

// The AnimBP the family's BeginPlay casts its mesh's animation instance to and keeps in `anim`; a class with no
// animation blueprint (the deer) keeps `anim` empty, as in the game.
inline constexpr const wchar_t* kAnimClass = L"kerfurOmegaV1_Skeleton_AnimBlueprint_Child_C";

// The feedback of a hit at `hitLoc`, the function the class's addDamage picks and calls: `hitHeadArmor` while
// `headArmor` is above zero, else `hitBoney` for a class with the `boney` flag, else `hitFlesh`. Each spawns an
// emitter and plays a sound at the point and touches no world state. Returns the function's name (a literal), or
// null when none played. Game thread.
const wchar_t* PlayHitFeedback(void* zombie, const FVector& hitLoc);

}  // namespace ue_wrap::zombie
