// ue_wrap/engine/engine_pose_follower.cpp -- see ue_wrap/engine/engine_pose_follower.h.

#include "ue_wrap/engine/engine_pose_follower.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cstdint>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

void* FnOn(void* object, const wchar_t* name) {
    return object && R::IsLive(object) ? R::FindDispatchFunctionCached(R::ClassOf(object), name) : nullptr;
}

bool SetFlag(void* component, const wchar_t* function, const wchar_t* param, bool on) {
    void* const fn = FnOn(component, function);
    if (!fn) return false;
    ParamFrame f(fn);
    return f.Set<bool>(param, on) && Call(component, f);
}

// Every rule KeepRelative over the identity the follower was made with: it stands where the leader does and is of its size (a
// body's meshes are scaled, and a pose at another scale misses every bone).
bool Attach(void* follower, void* leader) {
    void* const fn = FnOn(follower, L"K2_AttachToComponent");
    if (!fn) return false;
    ParamFrame f(fn);
    f.Set<void*>(L"Parent", leader);
    for (const wchar_t* rule : {L"LocationRule", L"RotationRule", L"ScaleRule"}) f.Set<uint8_t>(rule, 0);
    return Call(follower, f) && f.Get<bool>(L"ReturnValue");
}

bool Bind(void* follower, void* leader) {
    void* const fn = FnOn(follower, P::name::SetMasterPoseComponentFn);
    if (!fn || !Attach(follower, leader)) return false;
    ParamFrame f(fn);
    f.Set<void*>(L"NewMasterBoneComponent", leader);
    f.Set<bool>(L"bForceUpdate", true);
    return Call(follower, f);
}

bool Drawn(void* component) {
    bool visible = false, hidden = true;
    return ReadComponentVisible(component, visible) && ReadComponentHiddenInGame(component, hidden) && visible && !hidden;
}

// The leader's shadow flags: the game casts a player's own body's shadow by a setting, and a puppet's body casts none, or it
// cuts the player's flashlight beam.
void CopyShadow(void* from, void* to) {
    bool cast = false, dynamic = false, hidden = false, hasCast = false, hasHidden = false;
    if (!ReadComponentShadowFlags(from, cast, dynamic, hidden) || !ReadComponentShadowFlags(to, hasCast, dynamic, hasHidden))
        return;
    if (cast != hasCast) SetComponentCastShadow(to, cast);
    if (hidden != hasHidden) SetFlag(to, L"SetCastHiddenShadow", L"NewCastHiddenShadow", hidden);
}

}  // namespace

bool ReadSight(void* component, bool& ownerNoSee, bool& onlyOwnerSee) {
    void* const cls = component && R::IsLive(component) ? R::FindClass(L"PrimitiveComponent") : nullptr;
    const auto read = [&](const wchar_t* property, bool& out) {
        int32_t off = -1;
        uint8_t mask = 0;
        if (!cls || !R::FindBoolProperty(cls, property, off, mask) || off < 0) return false;
        out = (static_cast<const uint8_t*>(component)[off] & mask) != 0;
        return true;
    };
    return read(L"bOwnerNoSee", ownerNoSee) && read(L"bOnlyOwnerSee", onlyOwnerSee);
}

void CopySight(void* leader, void* follower) {
    bool ownerNoSee = false, onlyOwnerSee = false;
    if (ReadSight(leader, ownerNoSee, onlyOwnerSee) && SetFlag(follower, L"SetOwnerNoSee", L"bNewOwnerNoSee", ownerNoSee) &&
        SetFlag(follower, L"SetOnlyOwnerSee", L"bNewOnlyOwnerSee", onlyOwnerSee))
        return;
    UE_LOGW("engine_pose_follower: whom the body is drawn for was not copied to its outfit");
}

void* AddPoseFollower(void* actor, void* leader, void* mesh) {
    void* const cls = R::FindClass(P::name::SkeletalMeshComponentClass);
    void* const addFn = FnOn(actor, P::name::AddComponentByClassFn);
    void* const finishFn = FnOn(actor, P::name::FinishAddComponentFn);
    if (!cls || !addFn || !finishFn || !leader || !mesh) return nullptr;
    const FTransform identity{};
    ParamFrame add(addFn);
    add.Set<void*>(L"Class", cls);
    add.Set<bool>(L"bManualAttachment", true);
    add.SetRaw(L"RelativeTransform", &identity, sizeof(identity));
    add.Set<bool>(L"bDeferredFinish", true);
    if (!Call(actor, add)) return nullptr;
    void* const follower = add.Get<void*>(L"ReturnValue");
    if (!follower) return nullptr;
    ParamFrame finish(finishFn);
    finish.Set<void*>(L"Component", follower);
    finish.Set<bool>(L"bManualAttachment", true);
    finish.SetRaw(L"RelativeTransform", &identity, sizeof(identity));
    if (SetComponentCollisionEnabled(follower, 0) && SetSkeletalMesh(follower, mesh) && Call(actor, finish) &&
        Bind(follower, leader)) {
        FollowLeader(follower, leader);
        return follower;
    }
    DestroyComponent(follower, actor);
    return nullptr;
}

void FollowLeader(void* follower, void* leader) {
    const bool drawn = Drawn(leader);
    if (drawn) CopyShadow(leader, follower);
    if (Drawn(follower) != drawn) SetComponentVisible(follower, drawn, /*propagate=*/false);
}

}  // namespace ue_wrap::engine
