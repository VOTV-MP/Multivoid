// ue_wrap/actors/nail.cpp -- see ue_wrap/actors/nail.h.

#include "ue_wrap/actors/nail.h"

#include "ue_wrap/actors/save_record.h"  // PlausibleObjPtr
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::nail {
namespace {

namespace R = reflection;
namespace P = profile;

reflection::InstanceOffset g_actorA{L"actor_A"};
reflection::InstanceOffset g_actorB{L"actor_B"};

// The object pointer stored at `off` in `obj`, null when it is not a live object.
void* ReadObject(void* obj, int32_t off) {
    if (off < 0) return nullptr;
    void* p = nullptr;
    std::memcpy(&p, static_cast<const uint8_t*>(obj) + off, sizeof(p));
    return p && save_record::PlausibleObjPtr(p) && R::IsLive(p) ? p : nullptr;
}

// USceneComponent's K2_SetRelativeLocation or K2_SetRelativeRotation on `root`, with no sweep and a teleport.
bool SetRelative(void* root, const wchar_t* fnName, const wchar_t* param, const void* value, int32_t size) {
    void* const sc = R::FindClass(L"SceneComponent");
    void* const fn = sc ? R::FindFunction(sc, fnName) : nullptr;
    ParamFrame f(fn);
    return fn && f.valid() && f.SetRaw(param, value, size) && f.Set<bool>(L"bSweep", false) &&
           f.Set<bool>(L"bTeleport", true) && Call(root, f);
}

}  // namespace

bool IsNailClass(void* cls) {
    if (!cls) return false;
    void* const root = object_index::ClassByName(L"nail_C");
    return root && R::IsDescendantOfAny(cls, &root, 1);
}

bool ProcessKeys(void* nail) {
    if (!nail || !R::IsLive(nail)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(nail), L"processKeys");
    ParamFrame f(fn);
    return fn && f.valid() && Call(nail, f);
}

bool BreakConstraintOf(void* actor, const wchar_t* componentField) {
    if (!actor || !R::IsLive(actor)) return false;
    void* const c = ReadObject(actor, R::FindPropertyOffset(R::ClassOf(actor), componentField));
    void* const fn = c ? R::FindDispatchFunctionCached(R::ClassOf(c), L"BreakConstraint") : nullptr;
    ParamFrame f(fn);
    return fn && f.valid() && Call(c, f);
}

bool EndActors(void* nail, void*& a, void*& b) {
    a = b = nullptr;
    if (!nail || !R::IsLive(nail)) return false;
    const int32_t offA = g_actorA.Of(nail);
    const int32_t offB = g_actorB.Of(nail);
    if (offA < 0 && offB < 0) return false;
    a = ReadObject(nail, offA);
    b = ReadObject(nail, offB);
    return true;
}

bool AttachToWithRelative(void* actor, void* parent, const FVector& loc, const FRotator& rot) {
    if (!engine::AttachActorToActorKeepWorld(actor, parent, /*weld=*/true)) return false;
    void* const root = engine::RootComponentOf(actor);
    return root && SetRelative(root, L"K2_SetRelativeLocation", L"NewLocation", &loc, sizeof(loc)) &&
           SetRelative(root, L"K2_SetRelativeRotation", L"NewRotation", &rot, sizeof(rot));
}

bool ReadRelativeTransform(void* nail, FVector& loc, FRotator& rot) {
    void* const root = engine::RootComponentOf(nail);
    if (!root) return false;
    const uint8_t* const base = static_cast<const uint8_t*>(root);
    std::memcpy(&loc, base + P::off::USceneComponent_RelativeLocation, sizeof(loc));
    std::memcpy(&rot, base + P::off::USceneComponent_RelativeRotation, sizeof(rot));
    return true;
}

}  // namespace ue_wrap::nail
