// ue_wrap/actors/zombie.h -- engine access for the zombie family: npc_zombie_C and the Blueprint classes below it.
// What a client does for its mirror of one, whose own Blueprint graph is refused: the part of BeginPlay that
// is presentation (the animation instance the class keeps, and its walk blend), the hit feedback the class's
// addDamage plays, the skin and the rise from the ground. Engine-wrapper layer (principle 7): reflected reads, writes and calls, with no gameplay,
// network or coop state. Game thread. Implementation: src/ue_wrap/actors/zombie.cpp.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::zombie {

// BeginPlay's guarded cast, reproduced: the mesh's animation instance is written into the zombie's `anim` member
// only when its class is, or derives from, the kerfur Omega AnimBP the family shares (a class with no animation
// blueprint, the deer, keeps `anim` empty as in the game), and then `setRandomAnimation` picks the walk blend. True
// when every step that applies ran, or none applied; false, and said once per class, when a step that applies
// did not resolve or its call faulted. Game thread.
bool ApplyBeginPlayPresentation(void* zombie);

// The feedback of a hit at `hitLoc`, the function the class's addDamage picks and calls: `hitHeadArmor` while
// `headArmor` is above zero, else `hitBoney` for a class with the `boney` flag, else `hitFlesh`. Each spawns an
// emitter and plays a sound at the point and touches no world state. Returns the function's name (a literal), or
// null when none played. Game thread.
const wchar_t* PlayHitFeedback(void* zombie, const FVector& hitLoc);

// Of the family: npc_zombie_C or a class below it. False for null.
bool IsZombie(void* actor);

// `risen`: set by its landing, or by a spawner that wants it above ground at once. And the actor's own bHidden.
bool IsRisen(void* zombie);
bool IsHidden(void* zombie);

// The place of the mesh it wears in its `randomZombieSkin`, or -1: a class with no list, or a mesh that is not in it.
int SkinIndex(void* zombie);

// Wears the mesh at that place, and sets the presentation up again for the mesh's new animation instance. False when
// the list has no such place or the call did not run.
bool WearSkin(void* zombie, int index);

// The landing's show: `anim.rise` set and `riseTL` played from its start, whose step lifts the mesh. The caller unhides.
bool StartRise(void* zombie);

}  // namespace ue_wrap::zombie
