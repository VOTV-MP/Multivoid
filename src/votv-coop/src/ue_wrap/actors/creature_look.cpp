// ue_wrap/actors/creature_look.cpp -- see ue_wrap/actors/creature_look.h.

#include "ue_wrap/actors/creature_look.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/kismet_timer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>

namespace ue_wrap::creature_look {
namespace {

namespace P = profile;
namespace R = reflection;

constexpr const wchar_t* kBallAnimClass = L"tentacleBall_prot_Skeleton_AnimBlueprint1_C";

R::InstanceOffset g_springArm{L"SpringArm"};
R::InstanceOffset g_ballAnim{L"anim"};

void* LiveAt(void* base, size_t off) {
    void* const v = base ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(base) + off) : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}

void* Component(void* actor, R::InstanceOffset& at) {
    const int32_t off = at.Of(actor);
    return off >= 0 ? LiveAt(actor, static_cast<size_t>(off)) : nullptr;
}

// Says a step failed, once per step. False, so a step's failure reads `return Failed(...)`.
bool Failed(const char* step) {
    static const char* said[16] = {};
    static int count = 0;
    for (int i = 0; i < count; ++i)
        if (std::strcmp(said[i], step) == 0) return false;
    if (count < 16) said[count++] = step;
    UE_LOGW("creature_look: %s did not run on a mirror -- said once", step);
    return false;
}

// Mesh->K2_AttachToComponent(SpringArm, None, KeepRelative x3, true), as both graphs attach it.
bool AttachMeshToArm(void* character) {
    void* const mesh = LiveAt(character, P::off::ACharacter_Mesh);
    void* const arm = Component(character, g_springArm);
    if (!mesh || !arm) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(mesh), L"K2_AttachToComponent"));
    return f.valid() && f.Set<void*>(L"Parent", arm) && f.Set<uint8_t>(L"LocationRule", 0) &&
           f.Set<uint8_t>(L"RotationRule", 0) && f.Set<uint8_t>(L"ScaleRule", 0) &&
           f.Set<bool>(L"bWeldSimulatedBodies", true) && Call(mesh, f);
}

// A wait of `lo` to `hi` seconds, as the graphs roll it.
float Wait(float lo, float hi) {
    static std::minstd_rand s_rng{std::random_device{}()};
    return std::uniform_real_distribution<float>(lo, hi)(s_rng);
}

}  // namespace

bool ApplyGray(void* gray) {
    if (!gray || !R::IsLive(gray)) return false;
    if (!AttachMeshToArm(gray)) return Failed("the Gray's mesh attach");
    if (!kismet_timer::Set(gray, L"sound", Wait(5.f, 10.f), true)) return Failed("the Gray's hum timer");
    return true;
}

bool ApplyTentacleBall(void* ball) {
    if (!ball || !R::IsLive(ball)) return false;
    bool ok = true;
    if (!AttachMeshToArm(ball)) ok = Failed("the scout ball's mesh attach");
    // anim = Cast<the ball's AnimBP>(Mesh->GetAnimInstance()); another animation blueprint is the game's own failed cast.
    void* const mesh = LiveAt(ball, P::off::ACharacter_Mesh);
    void* const anim = mesh ? LiveAt(mesh, P::off::USkeletalMesh_AnimScriptInstance) : nullptr;
    void* const animBase = object_index::ClassByName(kBallAnimClass);
    void* const animCls = anim ? R::ClassOf(anim) : nullptr;
    const int32_t animOff = g_ballAnim.Of(ball);
    if (animCls && animBase && R::IsDescendantOfAny(animCls, &animBase, 1) && animOff >= 0)
        *reinterpret_cast<void**>(static_cast<uint8_t*>(ball) + animOff) = anim;
    else if (animOff < 0 || !mesh)
        ok = Failed("the scout ball's anim");
    if (!kismet_timer::Set(ball, L"goTalk", Wait(15.f, 30.f), false)) ok = Failed("the scout ball's chatter timer");
    return ok;
}

bool MeshOnArm(void* character) {
    if (!character || !R::IsLive(character)) return false;
    void* const mesh = LiveAt(character, P::off::ACharacter_Mesh);
    void* const arm = Component(character, g_springArm);
    return mesh && arm && engine::GetComponentAttachParent(mesh) == arm;
}

}  // namespace ue_wrap::creature_look
