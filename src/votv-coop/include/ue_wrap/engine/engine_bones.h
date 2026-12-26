// ue_wrap/engine/engine_bones.h -- skeletal-mesh reads: bone world positions and rotations by
// name, the lowest bone, which is how a body is put on the ground, and a mesh's heights in its
// reference pose. Engine-wrapper layer
// (principle 7): each call marshals one UFunction call or one reflected field access, with no
// gameplay, network or coop state. Game thread unless a declaration says otherwise.
// Implementation: src/ue_wrap/engine/engine_bones.cpp.

#pragma once

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <vector>
#include <cstdint>

namespace ue_wrap::engine {

// World Z of the lowest bone of the evaluated pose. A diagnostic: the kerfur skeleton mixes
// humanoid foot bones with a 'wheels_R_end', so this is not where a human skin's feet are.
bool GetLowestBoneWorldZ(void* skelMeshComp, float& outZ);

// World position of one bone: one GetSocketLocation dispatch per call (the FName cached per name),
// anchoring to the component transform when the bone is missing. False only on resolution failure.
// Game thread.
bool GetBoneWorldLocationByName(void* skelMeshComp, const wchar_t* boneName, FVector& outLoc);

// The same read with the bone's FName already interned (InternBoneName, engine_skel_physics.h): no name lookup per call.
bool GetBoneWorldLocation(void* skelMeshComp, const reflection::FName& bone, FVector& outLoc);

// World rotation of a bone or socket (GetSocketRotation); false if not found. Game thread.
bool GetBoneWorldRotationByName(void* skelMeshComp, const wchar_t* boneName, FRotator& outRot);

// The height of a bone in the mesh's reference pose, in the mesh's own units, whatever pose, place and turn the body has
// now: the bone's place in the world (GetSocketTransform) and how it differs from its reference one
// (GetDeltaTransformFromRefPose against a base that is no bone) are read back to back and solved for the reference one.
// False when the mesh has no bone of that name, a read did not run or the numbers are unusable. Game thread.
bool ReadBoneRefHeight(void* skinnedComponent, const wchar_t* boneName, float& z);

// The top of a skeletal mesh asset's imported bounds (its reference pose), in the mesh's own units. False when the read did
// not run. Game thread.
bool ReadMeshBoundsTop(void* skeletalMesh, float& top);

// One bone of the evaluated pose: world position and the parent's index in the same array (-1 =
// root).
struct BonePoint {
    FVector world;
    int32_t parent;
};

// Every bone's world position and parent index; the bone graph is cached per component, the
// positions re-read each call (one dispatch per bone: a diagnostic budget, never a hot path).
// Returns the bone count. Game thread.
int CollectSkeletonBonePoints(void* skelMeshComp, std::vector<BonePoint>& out);

}  // namespace ue_wrap::engine
