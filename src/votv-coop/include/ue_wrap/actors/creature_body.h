// ue_wrap/actors/creature_body.h -- the steps a creature Blueprint takes for its body, which a copy whose graph is
// refused does not run: the mesh hung on a component of the creature's own, the mesh's animation instance kept in the
// creature's `anim` member, and a mesh turned apart from the actor. Which component, by which rules and which AnimBP is
// the caller's.
// Engine-wrapper layer (principle 7): reflected reads, writes and calls, with no gameplay, network or coop state. Game
// thread. Implementation: src/ue_wrap/actors/creature_body.cpp.

#pragma once

#include <cstdint>

namespace ue_wrap::creature_body {

// The EAttachmentRule values K2_AttachToComponent takes: KeepRelative 0, KeepWorld 1, SnapToTarget 2.
struct AttachRules {
    uint8_t location = 0;
    uint8_t rotation = 0;
    uint8_t scale = 0;
};

// `creature`'s mesh attached, by `rules` and with its simulated bodies welded, to the component its property
// `component` holds. True when it was; false, and said once per class and step, when the creature has no live mesh,
// the component is not there or the call did not run. Game thread.
bool AttachMesh(void* creature, const wchar_t* component, const AttachRules& rules);

// BeginPlay's guarded cast, reproduced: the mesh's animation instance is written into `creature`'s `anim` member only
// when its class is, or derives from, `animClass`. True when it was written, or when the cast fails in the game too (no
// mesh, or another animation blueprint); false, and said once per class, when the class has no `anim`. Game thread.
bool KeepAnim(void* creature, const wchar_t* animClass);

// For a creature whose graph turns its mesh apart from the actor. Read answers the mesh's world yaw, false with no live
// mesh or when it cannot be read; Drive sets the mesh's world rotation to that yaw with pitch and roll 0. Game thread.
bool ReadMeshYaw(void* creature, float& yaw);
void DriveMeshYaw(void* creature, float yaw);

// The mesh turned with the actor: its relative rotation zero. False when the creature has no live mesh or the call did
// not run. Game thread.
bool TurnMeshWithActor(void* creature);

// What the creature's object property `property` holds; null when it has none or what it holds is not live. Game thread.
void* ComponentOf(void* creature, const wchar_t* property);

// BeginPlay's parent half: the ReceiveBeginPlay the nearest class above the creature's own declares, run on the
// creature, for a copy whose own BeginPlay is refused. True when it ran. Game thread.
bool RunParentBeginPlay(void* creature);

}  // namespace ue_wrap::creature_body
