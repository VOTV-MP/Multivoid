// ue_wrap/engine/engine_procmesh.h -- a UProceduralMeshComponent's sections, built as a box. Engine-wrapper layer
// (principle 7): each call marshals reflected UFunction calls on the component, with no gameplay, network or coop state.
// Game thread. Implementation: src/ue_wrap/engine/engine_procmesh.cpp.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace ue_wrap::engine::procmesh {

// ClearAllMeshSections and ClearCollisionConvexMeshes: no section is drawn and no convex hull stands. False on a null
// component or a call that did not dispatch.
bool Clear(void* proceduralMesh);

// One box as section `section`: six flat-shaded faces, half extents `half` about `centre`, both in the component's own
// space, front faces outward. With `collision` the box's eight corners are added as a convex hull (the shape a simulating
// body collides with). The section is made without trimesh collision. False when a call did not dispatch.
bool BuildBox(void* proceduralMesh, int32_t section, const FVector& centre, const FVector& half, bool collision);

}  // namespace ue_wrap::engine::procmesh
