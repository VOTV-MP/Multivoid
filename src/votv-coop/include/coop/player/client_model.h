// coop/player/client_model.h -- name-keyed body-skin assets and the ONE apply path.
//
// Every player carries a body-SKIN choice (docs/players.md). A skin name resolves to a converter
// pak's cooked assets:
//   mesh    /Game/Mods/VOTVCoop/<name>.<the mesh's object name, from coop/player/skin_registry>
//   texture /Game/Mods/VOTVCoop/tex_<name>.tex_<name>
// Every converter pak splices into the kerfurOmega_KelSkin template on the anthro
// kerfurOmegaV1_Skeleton, so the local AnimBP drives any skin one-to-one: only the SkeletalMesh,
// and a slot-0 'tex' MID, swap, and the AnimClass never changes. "dr_kel", or empty, is the native
// stock body with no pak.

// A skin file (coop/player/skin_registry's two name forms: this player's own, and the one the server gives out) has
// neither: its mesh and picture are what coop/player/file_skin_source answers, and it is Making while they are built.

#pragma once

#include "coop/player/file_skin_source.h"

#include <string>

namespace coop::client_model {

using Wearable = coop::file_skins::Wearable;

// True for "" / "dr_kel": the stock body (no pak assets involved).
bool IsNativeSkin(const std::string& name);

// The cooked USkeletalMesh for `name`, lazily loaded from the auto-mounted pak. Per-name cache with
// GUObjectArray-slot liveness revalidation: a level-change GC can collect a pak asset, so a cached
// hit is IsLiveAt-checked and re-loaded when stale -- a plain IsLive would miss the
// recycled-address case, since it dereferences the maybe-freed object itself. Null for a name the
// installed list does not hold, which costs no load, and when the asset does not load. Such a miss is
// kept for a few seconds, so it is not asked of the disk per puppet or per tick, and every caller
// inside them hears the same null (ForgetMisses ends it at once).
void* GetSkinMesh(const std::string& name);

// The skin's atlas texture (tex_<name> package), same cache discipline. Null
// when absent -- the mesh then renders with the stock kel material (mis-mapped
// but harmless).
void* GetSkinTexture(const std::string& name);

// CAN THIS BODY ACTUALLY WEAR THAT SKIN -- the ONE predicate, and it is exactly what
// `ApplySkinToBody` requires. It exists because two callers were asking a WEAKER question
// (`GetSkinMesh != nullptr`) than the apply enforces: a pak carrying a mesh but no
// `tex_<name>` passed the gate, was persisted and announced, and then failed to apply on the
// very next tick -- two contradictory chat lines and two wire announces in consecutive
// frames. A gate that does not ask what the operation asks is not a gate.
//
// One answer for everyone: Yes for a skin that ships with the game; a pak skin is Yes when both halves load, else No, a
// kept miss answering as the last probe did; a skin file is what coop/player/file_skin_source says, Making while it is
// built. Game thread (it may load).
Wearable CanWear(const std::string& name);

// Whether CanWear is Yes. Game thread.
bool CanWearSkin(const std::string& name);

// The next question about a name that missed asks the disk again: a new world and a player's own pick
// say so. A loaded asset is left as it is.
void ForgetMisses();

// THE apply path -- local pawn, fresh puppet and mid-session change all route here. Writes BOTH
// body slots, mesh_playerVisible and the inherited ACharacter::Mesh, which is the two-body
// invariant:
//   custom skin: SetSkeletalMesh(mesh) twice, then a slot-0 MID 'tex' override twice.
//   dr_kel:      SetSkeletalMesh(nativeMesh) twice, then SetMaterial(0, null) twice, clearing a
//                previous skin's MID so kel does not wear our atlas.
// `nativeMesh` is the pristine kel asset (local_body::NativeBodyMesh(), or the spawn-time
// baseline). Returns false when nothing was applied -- a custom mesh that would not resolve, a
// builtin kerfur skin whose class is still loading (skin_effects::Waits), or a null nativeMesh on a
// dr_kel apply -- and the caller keeps the current body and may apply again. Game thread only.
bool ApplySkinToBody(void* mainPlayerActor, const std::string& name, void* nativeMesh);

}  // namespace coop::client_model
