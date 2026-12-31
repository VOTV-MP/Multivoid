// ue_wrap/engine/engine_skel_physics.cpp -- see ue_wrap/engine/engine_skel_physics.h.

#include "ue_wrap/engine/engine_skel_physics.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

// The UFunction a component of its own class would dispatch, memoised per class; null when its class
// has none, said once per class by the memo's own miss handling.
void* FnOn(void* component, const wchar_t* name) {
    if (!component || !R::IsLive(component)) return nullptr;
    return R::FindDispatchFunctionCached(R::ClassOf(component), name);
}

// The bone's FName, interned once per distinct name. False when the name could not be made.
bool BoneFName(const wchar_t* boneName, R::FName& out) {
    static std::unordered_map<std::wstring, R::FName> sNames;
    auto it = sNames.find(boneName);
    if (it == sNames.end()) {
        const R::FName made = fname_utils::StringToFName(boneName);
        if (made.ComparisonIndex == 0 && made.Number == 0) return false;
        it = sNames.emplace(boneName, made).first;
    }
    out = it->second;
    return true;
}

// A pointer field at a reflection-resolved offset on a live object; null when the offset did not
// resolve or the pointee is dead.
void* ReadLivePtr(void* obj, int32_t off) {
    if (!obj || off < 0 || !R::IsLive(obj)) return nullptr;
    void* p = nullptr;
    std::memcpy(&p, reinterpret_cast<const uint8_t*>(obj) + off, sizeof(p));
    return (p && R::IsLive(p)) ? p : nullptr;
}

// The three rules of K2_DetachFromComponent (EDetachmentRule) and K2_AttachToComponent (EAttachmentRule).
constexpr uint8_t kDetachKeepWorld = 1;
constexpr uint8_t kAttachKeepRelative = 0;
constexpr uint8_t kAttachKeepWorld = 1;
constexpr uint8_t kAttachSnapToTarget = 2;

}  // namespace

void* GetPhysicsAssetOverride(void* skinnedComponent) {
    static int32_t off = -1;
    if (off < 0) {
        if (void* c = R::FindClass(L"SkinnedMeshComponent")) off = R::FindPropertyOffset(c, L"PhysicsAssetOverride");
    }
    return ReadLivePtr(skinnedComponent, off);
}

bool SetSkeletalPhysicsAsset(void* skinnedComponent, void* physicsAsset, bool forceReInit) {
    void* fn = FnOn(skinnedComponent, L"SetPhysicsAsset");
    if (!fn) return false;
    ParamFrame f(fn);
    f.Set<void*>(L"NewPhysicsAsset", physicsAsset);
    f.Set<bool>(L"bForceReInit", forceReInit);
    return Call(skinnedComponent, f);
}

bool SetAllBodiesSimulate(void* skeletalComponent, bool simulate) {
    void* fn = FnOn(skeletalComponent, L"SetAllBodiesSimulatePhysics");
    if (!fn) return false;
    ParamFrame f(fn);
    f.Set<bool>(L"bNewSimulate", simulate);
    return Call(skeletalComponent, f);
}

bool ReadComponentWorldTransform(void* sceneComponent, FTransform& out) {
    out = FTransform{};
    void* fn = FnOn(sceneComponent, L"K2_GetComponentToWorld");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!Call(sceneComponent, f)) return false;
    out = f.Get<FTransform>(L"ReturnValue");
    return true;
}

bool AttachedSpawnPlace(void* sceneComponent, uint8_t locationType, FVector& place) {
    if (!sceneComponent || !R::IsLive(sceneComponent)) return false;
    if (locationType == 1) return true;  // KeepWorldPosition
    FTransform t;
    if (!ReadComponentWorldTransform(sceneComponent, t)) return false;
    // KeepRelativeOffset (0) offsets from the component; the two snapping types start at it.
    const FVector v = locationType == 0 ? FVector{place.X * t.SX, place.Y * t.SY, place.Z * t.SZ} : FVector{};
    // v turned by the unit quaternion q, then moved: v + w * u + q x u + translation, with u = 2 q x v.
    const float ux = 2.f * (t.RotY * v.Z - t.RotZ * v.Y);
    const float uy = 2.f * (t.RotZ * v.X - t.RotX * v.Z);
    const float uz = 2.f * (t.RotX * v.Y - t.RotY * v.X);
    place = {t.TX + v.X + t.RotW * ux + (t.RotY * uz - t.RotZ * uy),
             t.TY + v.Y + t.RotW * uy + (t.RotZ * ux - t.RotX * uz),
             t.TZ + v.Z + t.RotW * uz + (t.RotX * uy - t.RotY * ux)};
    return true;
}

bool ReadAnyBodyAwake(void* primitiveComponent, bool& awake) {
    awake = false;
    void* fn = FnOn(primitiveComponent, L"IsAnyRigidBodyAwake");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!Call(primitiveComponent, f)) return false;
    awake = f.Get<bool>(L"ReturnValue");
    return true;
}

bool SetCollisionResponseToChannel(void* primitiveComponent, uint8_t channel, uint8_t response) {
    void* fn = FnOn(primitiveComponent, L"SetCollisionResponseToChannel");
    if (!fn) return false;
    ParamFrame f(fn);
    f.Set<uint8_t>(L"Channel", channel);
    f.Set<uint8_t>(L"NewResponse", response);
    return Call(primitiveComponent, f);
}

int GetCollisionResponseToChannel(void* primitiveComponent, uint8_t channel) {
    void* fn = FnOn(primitiveComponent, L"GetCollisionResponseToChannel");
    if (!fn) return -1;
    ParamFrame f(fn);
    f.Set<uint8_t>(L"Channel", channel);
    if (!Call(primitiveComponent, f)) return -1;
    return static_cast<int>(f.Get<uint8_t>(L"ReturnValue"));
}

bool InternBoneName(const wchar_t* boneName, R::FName& out) { return BoneFName(boneName, out); }

bool ReadBodyLinearVelocity(void* primitiveComponent, const R::FName& bone, FVector& velocity) {
    velocity = FVector{};
    void* fn = FnOn(primitiveComponent, L"GetPhysicsLinearVelocity");
    if (!fn) return false;
    ParamFrame f(fn);
    f.SetRaw(L"BoneName", &bone, sizeof(bone));
    if (!Call(primitiveComponent, f)) return false;
    velocity = f.Get<FVector>(L"ReturnValue");
    return true;
}

bool ReadBodyLinearVelocity(void* primitiveComponent, const wchar_t* boneName, FVector& velocity) {
    R::FName bone{};
    if (!BoneFName(boneName, bone)) {
        velocity = FVector{};
        return false;
    }
    return ReadBodyLinearVelocity(primitiveComponent, bone, velocity);
}

bool ReadBodySimulating(void* primitiveComponent, const wchar_t* boneName, bool& simulating) {
    simulating = false;
    R::FName bone{};
    if (!BoneFName(boneName, bone)) return false;
    void* fn = FnOn(primitiveComponent, L"IsSimulatingPhysics");
    if (!fn) return false;
    ParamFrame f(fn);
    f.SetRaw(L"BoneName", &bone, sizeof(bone));
    if (!Call(primitiveComponent, f)) return false;
    simulating = f.Get<bool>(L"ReturnValue");
    return true;
}

bool WriteBodyLinearVelocity(void* primitiveComponent, const R::FName& bone, const FVector& velocity) {
    void* fn = FnOn(primitiveComponent, L"SetPhysicsLinearVelocity");
    if (!fn) return false;
    ParamFrame f(fn);
    f.Set<FVector>(L"NewVel", velocity);
    f.Set<bool>(L"bAddToCurrent", false);
    f.SetRaw(L"BoneName", &bone, sizeof(bone));
    return Call(primitiveComponent, f);
}

bool WriteBodyLinearVelocity(void* primitiveComponent, const wchar_t* boneName, const FVector& velocity) {
    R::FName bone{};
    if (!BoneFName(boneName, bone)) return false;
    return WriteBodyLinearVelocity(primitiveComponent, bone, velocity);
}

bool DetachComponentKeepWorld(void* sceneComponent) {
    void* fn = FnOn(sceneComponent, L"K2_DetachFromComponent");
    if (!fn) return false;
    ParamFrame f(fn);
    f.Set<uint8_t>(L"LocationRule", kDetachKeepWorld);
    f.Set<uint8_t>(L"RotationRule", kDetachKeepWorld);
    f.Set<uint8_t>(L"ScaleRule", kDetachKeepWorld);
    f.Set<bool>(L"bCallModify", true);
    return Call(sceneComponent, f);
}

bool AttachComponentSnapToTarget(void* sceneComponent, void* parent) {
    void* fn = FnOn(sceneComponent, L"K2_AttachToComponent");
    if (!fn || !parent || !R::IsLive(parent)) return false;
    ParamFrame f(fn);
    f.Set<void*>(L"Parent", parent);  // SocketName stays NAME_None (a zeroed frame)
    f.Set<uint8_t>(L"LocationRule", kAttachSnapToTarget);
    f.Set<uint8_t>(L"RotationRule", kAttachSnapToTarget);
    f.Set<uint8_t>(L"ScaleRule", kAttachKeepWorld);
    f.Set<bool>(L"bWeldSimulatedBodies", false);
    return Call(sceneComponent, f) && f.Get<bool>(L"ReturnValue");
}

bool AttachComponentKeepRelative(void* sceneComponent, void* parent, bool weld) {
    void* fn = FnOn(sceneComponent, L"K2_AttachToComponent");
    if (!fn || !parent || !R::IsLive(parent)) return false;
    ParamFrame f(fn);
    f.Set<void*>(L"Parent", parent);  // SocketName stays NAME_None (a zeroed frame)
    f.Set<uint8_t>(L"LocationRule", kAttachKeepRelative);
    f.Set<uint8_t>(L"RotationRule", kAttachKeepRelative);
    f.Set<uint8_t>(L"ScaleRule", kAttachKeepRelative);
    f.Set<bool>(L"bWeldSimulatedBodies", weld);
    return Call(sceneComponent, f) && f.Get<bool>(L"ReturnValue");
}

void* GetComponentAttachParent(void* sceneComponent) {
    return ReadLivePtr(sceneComponent, static_cast<int32_t>(P::off::USceneComponent_AttachParent));
}

bool GetComponentRelativeTransform(void* sceneComponent, FVector& loc, FRotator& rot) {
    if (!sceneComponent || !R::IsLive(sceneComponent)) return false;
    const auto* base = reinterpret_cast<const uint8_t*>(sceneComponent);
    std::memcpy(&loc, base + P::off::USceneComponent_RelativeLocation, sizeof(loc));
    std::memcpy(&rot, base + P::off::USceneComponent_RelativeRotation, sizeof(rot));
    return true;
}

bool SetComponentRelativeTransform(void* sceneComponent, const FVector& loc, const FRotator& rot) {
    void* fn = FnOn(sceneComponent, L"K2_SetRelativeLocationAndRotation");
    if (!fn) return false;
    ParamFrame f(fn);
    f.Set<FVector>(L"NewLocation", loc);
    f.Set<FRotator>(L"NewRotation", rot);
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);
    return Call(sceneComponent, f);
}

bool SetComponentWorldLocation(void* sceneComponent, const FVector& location) {
    void* fn = FnOn(sceneComponent, L"K2_SetWorldLocation");
    if (!fn) return false;
    ParamFrame f(fn);
    f.Set<FVector>(L"NewLocation", location);
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);  // the FHitResult out-param's frame space is allocated by ParamFrame
    return Call(sceneComponent, f);
}

}  // namespace ue_wrap::engine
