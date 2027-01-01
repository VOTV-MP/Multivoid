// ue_wrap/actors/alien_jump.h -- the jumping alien cutout (alienJump_C).
//
// A hidden cutout with a trigger box a fixed distance from it. The box's overlap shows it, sets `canJump` and plays its
// `Audio`; its begin play arms a 0.1 s timer that, once the player is in sight, throws (spawn), hides it and destroys it
// three seconds later. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::alien_jump {

// Whether `actor` is an alienJump_C.
bool IsClass(void* actor);

// Its `canJump`: set by the box, cleared by the throw. False when it cannot be read.
bool ReadCanJump(void* actor, bool& out);

// Its `bHidden`. False when it cannot be read.
bool ReadHidden(void* actor, bool& out);

// Shows it, as the box's own script does, and activates its `Audio`. False when either call did not run.
bool ShowWithCry(void* actor);

// Hides it.
bool Hide(void* actor);

// Where its trigger `Box` stands, which is not where the cutout does. False when it cannot be read.
bool TriggerPlace(void* actor, FVector& out);

}  // namespace ue_wrap::alien_jump
