// ue_wrap/engine/engine_hurt_flash.h -- the puppet's hurt flash: its two body meshes' own pictures repainted under a
// dark red layer, and put back. Engine-wrapper layer (principle 7): each call marshals reflected UFunction calls, with no
// gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/engine/engine_hurt_flash.cpp.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <vector>

namespace ue_wrap::engine {

// SavedMaterial (types.h) is what the tint changed on one slot; the puppet renders two body meshes, the native
// ACharacter slot and mesh_playerVisible, so the saved set spans both. The caller owns the vector and ends it with
// RestoreHurtTint or DiscardHurtTint.
using ue_wrap::SavedMaterial;

// Tint every slot of both body meshes that has a picture parameter (`tex`, else `diffuse`): the picture is drawn into a
// render target under the red layer and set in its place, on the slot's own dynamic instance or on one made of its
// material. A slot with no picture stays as it is. False when nothing was tinted, and when `saved` is not empty (a
// flash is on: a second apply would take the target for the original). Game thread.
bool ApplyHurtTint(void* puppet, std::vector<SavedMaterial>& saved);

// Put every slot back as `saved` has it, then discard. Game thread.
void RestoreHurtTint(std::vector<SavedMaterial>& saved);

// Release the targets and pins with no write to any slot, for a body that is gone. Game thread.
void DiscardHurtTint(std::vector<SavedMaterial>& saved);

// [dev] How long the last apply took, in microseconds. Game thread.
long long HurtTintLastBuildUs();

// The material in `slot` of one of the puppet's two visible body meshes (the native character mesh when
// `playerVisible` is false, mesh_playerVisible when true) -- the override when one is set, else the mesh's own --
// or null. Game thread.
void* PuppetBodyMaterial(void* puppet, bool playerVisible, int32_t slot);

// Resolve the tint's functions and names once per puppet spawn, so the first flash walks no object array. Game thread.
void ResolveHurtTintCalls();

// A loaded UMaterialInterface by object name; nullptr if not loaded. Game thread.
void* ResolveMaterialByName(const wchar_t* name);

}  // namespace ue_wrap::engine
