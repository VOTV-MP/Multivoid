// ue_wrap/actors/prop_fire.h -- the prop's fire members: the flame a prop carries once it burns, and the verbs that
// light it. Engine-wrapper layer (principle 7). Implementation: src/ue_wrap/actors/prop_fire.cpp.

#pragma once

namespace ue_wrap::prop {

// Whether the prop's `flameBase` (an object field of prop_C) holds a live object, so whether the prop is burning.
// False when the prop's class declares no such field. Game thread.
bool PropFlameBaseValid(void* prop);

// The prop's attemptIgnite(), resolved on its own class (FindDispatchFunctionCached). False when the function does
// not resolve or the call could not run. Game thread.
bool CallAttemptIgnite(void* prop);

// The prop_C's ignite(fuel) on `prop`, resolved on its own class as above. False when the function does not resolve
// or the call could not run. Game thread.
bool CallIgnite(void* prop, float fuel);

// The prop's `extinguishFire()`, resolved on its own class as above: the game's own end of a prop's fire, which puts the flame
// component out and destroys it. True when it ran, or when the prop has no flame to put out. False when the function does not
// resolve or the call could not run. Game thread.
bool CallExtinguishFire(void* prop);

// Whether the prop is a class that keeps its fire in a field of its own and not in a flame component: the torch (prop_torch_C,
// its `burning`). Game thread.
bool HasOwnFlame(void* prop);

// The fire a prop carries now: its flame component (`flameBase`, live) reads `isBurning`, or for a class with its own flame
// (HasOwnFlame) that field. False for a prop whose flame is gone or that declares none. Game thread.
bool PropBurning(void* prop);

// Whether `obj` is a flammable component (comp_flammable_C), by its class's name. Game thread.
bool IsFlammableComponent(void* obj);

// The actor a flammable component (comp_flammable_C) burns, its `owner`; null when the component has none. Game thread.
void* FlammableOwner(void* component);

// Calls `visit(ctx, actor)` for each entry of the gamemode's `allBurningObjects`, the actors with a burning flammable (a copy of
// the list is walked, so the visit may change it). A stale entry stays until its owner's extinguish removes it, so the caller reads
// the state it wants of the actor. Nothing is called when the gamemode or the list is not there. Game thread.
void ForEachBurningObject(void (*visit)(void* ctx, void* actor), void* ctx);

// The health of the prop's `physicsImpact` component, the figure its fire damage and its impacts take from before the
// component destroys the prop (comp_physicsImpact_C: the burning prop's `fireDamage` subtracts 4 to 5 each hit). Read, and
// written in place with no call and none of the component's own side effects. False, nothing written, when the prop has no
// live component or the component declares no `health`. Game thread.
bool ReadImpactHealth(void* prop, float& out);
bool WriteImpactHealth(void* prop, float health);
// The figure the component's `init` sets its health to: `damageData.health` on the same component. False under the same
// conditions as ReadImpactHealth, or when the struct's member does not resolve. Game thread.
bool ReadImpactMaxHealth(void* prop, float& out);

}  // namespace ue_wrap::prop
