// ue_wrap/engine/engine_hurt_flash.h -- the puppet's hurt flash: its two body meshes' own pictures repainted in
// red, and put back. Engine-wrapper layer (principle 7): each call marshals reflected UFunction calls, with no
// gameplay, network or coop state. Game thread. Implementation: src/ue_wrap/engine/engine_hurt_flash.cpp.

#pragma once

#include "ue_wrap/core/types.h"

#include <array>
#include <cstdint>
#include <vector>

namespace ue_wrap::engine {

// SavedMaterial (types.h) is what the tint changed on one slot; the puppet renders two body meshes, the native
// ACharacter slot and mesh_playerVisible, so the saved set spans both. The caller owns the vector and ends it with
// RestoreHurtTint or DiscardHurtTint.
using ue_wrap::SavedMaterial;

// Tint every slot of both body meshes that has a picture parameter (`tex`, else `diffuse`): the picture is drawn into a
// render target reddened and set in its place, on the slot's own dynamic instance or on one made of its
// material. A slot with no picture stays as it is. False when nothing was tinted, and when `saved` is not empty (a
// flash is on: a second apply would take the target for the original). `outfits`: the meshes worn over the body, tinted
// with it, null where there is none. Game thread.
bool ApplyHurtTint(void* puppet, std::vector<SavedMaterial>& saved, const std::array<void*, 2>& outfits = {});

// Put every slot back as `saved` has it, then discard. Game thread.
void RestoreHurtTint(std::vector<SavedMaterial>& saved);

// Release the targets and pins with no write to any slot, for a body that is gone. Game thread.
void DiscardHurtTint(std::vector<SavedMaterial>& saved);

// [dev] How long the last apply took, in microseconds. Game thread.
long long HurtTintLastBuildUs();

// [dev] What one slot of a puppet's body shows, for coop/dev/hurt_tint_drill, which judges the tint by it.
struct HurtSlot {
    bool playerVisible = false;  // mesh_playerVisible, else the native character mesh
    int32_t slot = 0;
    void* material = nullptr;     // what shows there
    void* ownOverride = nullptr;  // the component's own override, null where the mesh's material shows
    void* parent = nullptr;       // the material's parent, when it is a dynamic instance
    void* picture = nullptr;      // the picture parameter's texture; an asset material's is read through a throwaway instance
    bool renderTarget = false;    // the picture is a render target
};

// [dev] Every slot of both body meshes, the character mesh first. False when the puppet or the calls do not resolve.
// Game thread.
bool ReadHurtSlots(void* puppet, std::vector<HurtSlot>& out);

// [dev] The drill's red arm: an apply makes its targets and leaves every picture parameter as it was. Game thread.
void SetHurtTintLeavesPicture(bool leaves);

// The material in `slot` of one of the puppet's two visible body meshes (the native character mesh when
// `playerVisible` is false, mesh_playerVisible when true) -- the override when one is set, else the mesh's own --
// or null. Game thread.
void* PuppetBodyMaterial(void* puppet, bool playerVisible, int32_t slot);

// Resolve the tint's functions and names once per puppet spawn, so the first flash walks no object array. Game thread.
void ResolveHurtTintCalls();

// A loaded UMaterialInterface by object name; nullptr if not loaded. Game thread.
void* ResolveMaterialByName(const wchar_t* name);

}  // namespace ue_wrap::engine
