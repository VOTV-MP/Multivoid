// ue_wrap/engine/engine_anim.cpp -- see ue_wrap/engine/engine_anim.h.

#include "ue_wrap/engine/engine_anim.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstddef>
#include <cstdint>

namespace ue_wrap::anim {

namespace R = reflection;

namespace {

// The live object in the pointer slot `off` bytes into `base`; null for a null or dead one.
void* LiveAt(void* base, size_t off) {
    if (!base || !R::IsLive(base)) return nullptr;
    void* const object = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(base) + off);
    return object && R::IsLive(object) ? object : nullptr;
}

}  // namespace

void* CharacterMesh(void* character) { return LiveAt(character, profile::off::ACharacter_Mesh); }

void* RunningAnimInstance(void* skeletalMeshComponent) {
    return LiveAt(skeletalMeshComponent, profile::off::USkeletalMesh_AnimScriptInstance);
}

void* AnimInstanceOf(void* skeletalMeshComponent) {
    if (!skeletalMeshComponent || !R::IsLive(skeletalMeshComponent)) return nullptr;
    ParamFrame get(R::FindDispatchFunctionCached(R::ClassOf(skeletalMeshComponent), L"GetAnimInstance"));
    if (!get.valid() || !Call(skeletalMeshComponent, get)) return nullptr;
    void* const instance = get.Get<void*>(L"ReturnValue");
    return instance && R::IsLive(instance) ? instance : nullptr;
}

bool IsAnyMontagePlaying(void* skeletalMeshComponent) {
    void* const instance = AnimInstanceOf(skeletalMeshComponent);
    if (!instance) return false;
    // The frame is zeroed, so its `Montage` is the null that means any.
    ParamFrame playing(R::FindDispatchFunctionCached(R::ClassOf(instance), L"Montage_IsPlaying"));
    return playing.valid() && Call(instance, playing) && playing.Get<bool>(L"ReturnValue");
}

}  // namespace ue_wrap::anim
