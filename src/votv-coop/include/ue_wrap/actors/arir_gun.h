// ue_wrap/actors/arir_gun.h -- engine access for the arir gun (prop_arirGun_C and the classes below it) and the beam it
// spawns (arirGun_shoot_C). The gun's `opened` is its barrel's state and `anim` is true while that montage plays;
// `fireBeam` spawns a beam from its `fire` arrow when `reload` is not above zero. The beam's begin play traces 15000 units
// ahead, pushes and damages what it meets, and then draws its line, its light and its flash. Engine-wrapper layer
// (principle 7): reflected reads and calls, with no gameplay, network or coop state. Game thread.
// Implementation: src/ue_wrap/actors/arir_gun.cpp.

#pragma once

#include "ue_wrap/core/types.h"  // FRotator

namespace ue_wrap::arir_gun {

// By the class chain. False for null.
bool IsGun(void* actor);
bool IsBeam(void* actor);

// The gun's `opened` and `anim`. False when `gun` is no gun or a member does not resolve.
bool ReadOpen(void* gun, bool& opened, bool& animating);

// The action wheel's open and close, run on the gun (actionOptionIndex); the gun ignores it while its montage plays.
bool ToggleOpen(void* gun);

// Turns the gun as its own shot turns it for a view along `aim`: its back to the view, so its arrow points along it.
bool AimAlong(void* gun, const FRotator& aim);

// `reload` set to nothing left, then `fireBeam`.
bool Fire(void* gun);

// The gun's one-shot flag of its hard hit (`fired`, saved with it) and the wait left before it fires again (`reload`, in
// seconds, counted down by its tick).
bool ReadFired(void* gun, bool& fired);
bool SetFired(void* gun, bool fired);
bool ReadReload(void* gun, float& seconds);

// The gun a beam was fired by (its `gun`), null when unset.
void* GunOf(void* beam);

// What a beam shows without its trace: the particle beam's far end, the line light laid along it and the flash from its
// start, by the calls the begin play itself ends with. No trace, damage, impulse or sound at a hit.
bool DrawLook(void* beam);

}  // namespace ue_wrap::arir_gun
