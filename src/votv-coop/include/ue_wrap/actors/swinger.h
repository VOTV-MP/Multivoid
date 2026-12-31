// ue_wrap/actors/swinger.h -- standalone engine access for VOTV openable container lids
// (Aprop_swinger_C). Principle-7 engine-wrapper layer (no network/coop state).
//
// Aprop_swinger_C is the generic hinged-lid prop: fridge doors, safe doors, microwave doors,
// cabinet, cupboard and drawer lids all inherit it. Its open state is `opened`; the canonical
// entry points are Open(bool Damage) and Close(). It is an Aprop_C, so its cross-peer identity
// is the inherited Aprop_C::Key (read through ue_wrap::prop::GetKeyString) -- NOTE: a
// child-actor lid, a fridge door spawned by its parent say, may carry a per-peer NewGuid Key
// that is NOT cross-peer stable; coop::interactable_sync's install-time keysHash diagnostic
// surfaces that, and an unresolvable key simply expires harmlessly.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::swinger {

// Resolve prop_swinger_C + the `opened` offset + the Open / Close UFunctions.
// Idempotent; true once resolved. Game thread.
bool EnsureResolved();

// True iff `obj`'s class is prop_swinger_C or a subclass (fridge/safe/microwave/
// cabinet door, etc.). False if not yet resolved.
bool IsSwinger(void* obj);

// Read the lid's `opened` bool into `on`. False if the read could not be made.
bool TryReadOpen(void* swinger, bool& on);

// Read whether the lid can lock, its `isLockable`: a lockable lid ticks after it opens and closes
// itself at rest, and refuses open() while `locked`. False if the read could not be made. Game thread.
bool TryReadLockable(void* swinger, bool& lockable);

// Read whether a held lid turns only as the mouse pulls it: not `isVertical` (a bin's cap, which falls by its own weight),
// not `isHeavy` (a grab opens it and it takes no mouse), not `locked` (it refuses the grab) and with no `spring` that
// pushes it open. A lockable lid counts: it closes itself only once it was swung out and is back at its closed place.
// False if the read could not be made. Game thread.
bool TryReadTurnsOnlyByHand(void* swinger, bool& byHand);

// Read the lid's StaticMesh component's RelativeRotation (the member of USceneComponent, at the fixed offset
// sdk_profile.h names): the angle the hinge holds against the lid's parent while the mesh is attached, or the
// stale value the engine keeps once the mesh simulates detached. False for a lid with no live mesh. Game thread.
bool TryReadMeshRelativeRotation(void* swinger, FRotator& out);

// Open(damage) / Close(). MUST run on the game thread. `damage` is the BP's
// Open(bool Damage) param -- false for a normal (player/receiver) open. Return
// false on null / unresolved UFunction.
bool CallOpen(void* swinger, bool damage);
bool CallClose(void* swinger);

}  // namespace ue_wrap::swinger
