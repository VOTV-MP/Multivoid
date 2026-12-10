// ue_wrap/engine/emitter_attach.h -- a particle emitter attached to an actor's root component, as a Blueprint's own component
// attaches one, and its end.
//
// SpawnAttachedAtBoundsCentre is GameplayStatics::SpawnEmitterAttached of an emitter template on the actor's root, placed at the
// centre of the root's bounds in the root's own space: the transform the zero-g component's Blueprint builds (K2_GetComponentToWorld,
// GetComponentBounds, InverseTransformLocation) before it spawns its emitter. Deactivate is the emitter component's own Deactivate.
// Engine-wrapper layer (principle 7): no gameplay or network logic.

#pragma once

namespace ue_wrap::emitter {

// The particle system component the spawn returned, or null when the actor has no root, a call did not run or the template is null.
// Auto-destroying, auto-activating, no pooling. Game thread.
void* SpawnAttachedAtBoundsCentre(void* actor, void* emitterTemplate);

// Deactivate `emitterComponent`; false when the call did not run. Game thread.
bool Deactivate(void* emitterComponent);

}  // namespace ue_wrap::emitter
