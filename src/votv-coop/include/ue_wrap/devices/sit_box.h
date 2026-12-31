// ue_wrap/devices/sit_box.h -- the seats of a prop a player sits on: its sitBox_C child actors, one per place (a sofa has
// three). A box is numbered by the name of the child-actor component that made it, so its number is the same on every machine.
// Engine-wrapper layer: no coop state. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::sit_box {

inline constexpr int kMaxBoxes = 8;   // more than any prop of the game has

// The number of `box` among `chair`'s own, or -1 when it is none of them.
int IndexOf(void* chair, void* box);

// `chair`'s box number `index`, or null.
void* At(void* chair, int index);

// The box the player sits at (mainPlayer_C::sitPlace), or null.
void* PlaceOf(void* player);

// Where the game's sit puts the capsule of a player at `box`: the box's `sitting` component's place, in the box's own axes.
bool CapsuleAt(void* box, FVector& loc, FRotator& rot);

// Where another player's body stands to be drawn sitting there: the AnimBP's seat pose draws the pelvis behind and above its
// actor.
bool BodyAt(void* box, FVector& loc, FRotator& rot);

}  // namespace ue_wrap::sit_box
