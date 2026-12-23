// ue_wrap/actors/kerfur_hold.h -- the object a kerfur Omega carries (take_object).
//
// 0.9.0n kerfurOmega_C: holdObject_kerf(player, actor) is take_object's body. With nothing held it spawns the actor's
// record as a new prop attached to `grabPivot`, writes `holdObject` and `holdObjectData`, destroys the player's actor
// and raises the arms (grabAnimation). dropObject spawns the held prop's record as a free prop where the Omega
// stands, destroys the held one and lowers the arms. Engine access only (principle 7). Game thread.

#pragma once

namespace ue_wrap::kerfur_hold {

// The Omega's `holdObject`, null in `held` when it holds nothing live. False when `omega` is no live Omega or the
// field does not resolve.
bool ReadHeld(void* omega, void*& held);

// The scene component the held prop hangs on (`grabPivot`), or null.
void* GrabPivot(void* omega);

// The game's dropObject. False when it could not run.
bool CallDropObject(void* omega);

// The game's grabAnimation: the arms raised to carry, or lowered. False when it could not run.
bool CallGrabAnimation(void* omega, bool raise);

// What the Omega's own tick does for its hands each frame, for a copy whose tick is off: `grabPivot` goes to the middle of
// the two hand pivots, and the animation is told that point (`grabLoc`). False when a part does not read.
bool FollowHands(void* omega);

}  // namespace ue_wrap::kerfur_hold
