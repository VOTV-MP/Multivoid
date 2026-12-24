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

// GetNumSections; -1 for a null component or a call that did not dispatch.
int32_t Sections(void* proceduralMesh);

// The component's LocalBounds as a centre and a half extent in its own space, read at the layout the engine reflects
// (resolved once per class: an FBox's Min and Max, or an FBoxSphereBounds' Origin and BoxExtent, told apart by the struct's
// member names). False, said once, when the class reflects no readable box, and when no section has made one yet.
bool LocalBounds(void* proceduralMesh, FVector& centre, FVector& half);

}  // namespace ue_wrap::engine::procmesh
