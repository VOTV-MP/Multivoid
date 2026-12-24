// ue_wrap/engine/static_mesh_asset.h -- reads of the UStaticMesh a StaticMeshComponent shows: its surface and its volume,
// both of the asset itself, whatever the component overrides. Engine-wrapper layer (principle 7). Game thread.

#pragma once

#include <string>

namespace ue_wrap::static_mesh_asset {

// The name of the physical material of the asset's material slot 0, as UStaticMesh::GetMaterial(0) then
// GetPhysicalMaterial() answer it. Empty when the component shows no asset or a step does not run.
std::wstring SurfaceName(void* component);

// The asset's volume in cubic centimetres, as the game's own bpCodeLib::meshConvexVolume2 measures it. False when the
// component shows no asset or the call does not run.
bool ConvexVolume(void* component, float& cm3);

}  // namespace ue_wrap::static_mesh_asset
