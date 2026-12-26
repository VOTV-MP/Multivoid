// ue_wrap/actors/creature_body.cpp -- see ue_wrap/actors/creature_body.h.

#include "ue_wrap/actors/creature_body.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <cstddef>
#include <cstring>

namespace ue_wrap::creature_body {
namespace {

namespace P = profile;
namespace R = reflection;

R::InstanceOffset g_anim{L"anim"};

// A live object in the pointer slot `off` bytes into `base`, or null.
void* LiveAt(void* base, size_t off) {
    void* p = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(base) + off);
    return (p && R::IsLive(p)) ? p : nullptr;
}

// Says a step failed, once per step for this creature's class (keyed by the class's name, which a world change does
// not move). False, so a step's failure reads `return Failed(...)`.
bool Failed(void* creature, const char* step) {
    struct Seen {
        R::FName    cls;
        const char* step;
    };
    static Seen seen[32];
    static int count = 0;
    const R::FName& name = R::NameOf(R::ClassOf(creature));
    for (int i = 0; i < count; ++i)
        if (seen[i].cls.ComparisonIndex == name.ComparisonIndex && seen[i].cls.Number == name.Number &&
            std::strcmp(seen[i].step, step) == 0)
            return false;
    if (count < 32) seen[count++] = Seen{name, step};
    UE_LOGW("creature_body: %ls mirror presentation step '%s' did not run", R::ClassNameOf(creature).c_str(), step);
    return false;
}

}  // namespace

bool AttachMesh(void* creature, const wchar_t* component, const AttachRules& rules) {
    if (!creature || !R::IsLive(creature)) return false;
    void* const mesh = LiveAt(creature, P::off::ACharacter_Mesh);
    if (!mesh) return Failed(creature, "mesh");
    const int32_t off = R::FindPropertyOffset(R::ClassOf(creature), component);
    void* const parent = off >= 0 ? LiveAt(creature, static_cast<size_t>(off)) : nullptr;
    void* const fn = parent ? R::FindDispatchFunctionCached(R::ClassOf(mesh), L"K2_AttachToComponent") : nullptr;
    ParamFrame f(fn);
    if (!fn || !f.valid()) return Failed(creature, "attach");
    const R::FName none{};
    f.Set<void*>(L"Parent", parent);
    f.SetRaw(L"SocketName", &none, sizeof(none));
    f.Set<uint8_t>(L"LocationRule", rules.location);
    f.Set<uint8_t>(L"RotationRule", rules.rotation);
    f.Set<uint8_t>(L"ScaleRule", rules.scale);
    f.Set<bool>(L"bWeldSimulatedBodies", true);
    return Call(mesh, f) || Failed(creature, "attach");
}

bool KeepAnim(void* creature, const wchar_t* animClass) {
    if (!creature || !R::IsLive(creature)) return false;
    void* mesh = LiveAt(creature, P::off::ACharacter_Mesh);
    void* anim = mesh ? LiveAt(mesh, P::off::USkeletalMesh_AnimScriptInstance) : nullptr;
    void* base = object_index::ClassByName(animClass);
    void* instanceCls = anim ? R::ClassOf(anim) : nullptr;
    // The cast fails in the game when the mesh runs no animation blueprint of the class: nothing to do.
    if (!instanceCls || !base || !R::IsDescendantOfAny(instanceCls, &base, 1)) return true;

    const int32_t off = g_anim.Of(creature);
    if (off < 0) return Failed(creature, "anim");
    *reinterpret_cast<void**>(static_cast<uint8_t*>(creature) + off) = anim;
    return true;
}

bool ReadMeshYaw(void* creature, float& yaw) {
    void* const mesh = creature && R::IsLive(creature) ? LiveAt(creature, P::off::ACharacter_Mesh) : nullptr;
    FRotator turn{};
    if (!mesh || !engine::TryGetComponentWorldRotation(mesh, turn)) return false;
    yaw = turn.Yaw;
    return true;
}

void DriveMeshYaw(void* creature, float yaw) {
    void* const mesh = creature && R::IsLive(creature) ? LiveAt(creature, P::off::ACharacter_Mesh) : nullptr;
    if (mesh) engine::SetComponentWorldRotation(mesh, FRotator{0.f, yaw, 0.f});
}

bool TurnMeshWithActor(void* creature) {
    void* const mesh = creature && R::IsLive(creature) ? LiveAt(creature, P::off::ACharacter_Mesh) : nullptr;
    return mesh && engine::SetComponentRelativeRotation(mesh, FRotator{});
}

void* ComponentOf(void* creature, const wchar_t* property) {
    if (!creature || !R::IsLive(creature)) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(creature), property);
    return off >= 0 ? LiveAt(creature, static_cast<size_t>(off)) : nullptr;
}

bool RunParentBeginPlay(void* creature) {
    if (!creature || !R::IsLive(creature)) return false;
    void* fn = nullptr;
    for (void* cls = R::SuperStructOf(R::ClassOf(creature)); cls && !fn; cls = R::SuperStructOf(cls))
        fn = R::FindFunction(cls, L"ReceiveBeginPlay");
    ParamFrame f(fn);
    if (!fn || !f.valid()) return Failed(creature, "parent begin play");
    return Call(creature, f) || Failed(creature, "parent begin play");
}

}  // namespace ue_wrap::creature_body
