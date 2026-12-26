// ue_wrap/engine/emitter_attach.cpp -- see ue_wrap/engine/emitter_attach.h.

#include "ue_wrap/engine/emitter_attach.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>

namespace ue_wrap::emitter {
namespace {

namespace R = reflection;
using ue_wrap::FVector;

// The bounds' centre of `component` in the component's own space (comp_zerog.cpp: InverseTransformLocation(K2_GetComponentToWorld,
// GetComponentBounds' origin)). False when a call did not run.
bool BoundsCentreLocal(void* component, FVector& out) {
    ParamFrame toWorld(R::FindDispatchFunctionCached(R::ClassOf(component), L"K2_GetComponentToWorld"));
    if (!toWorld.valid() || !Call(component, toWorld)) return false;
    const FTransform xf = toWorld.Get<FTransform>(L"ReturnValue");
    void* const ksl = R::FindClassDefaultObject(L"KismetSystemLibrary");
    ParamFrame bounds(ksl ? R::FindDispatchFunctionCached(R::ClassOf(ksl), L"GetComponentBounds") : nullptr);
    if (!bounds.valid() || !bounds.Set<void*>(L"Component", component) || !Call(ksl, bounds)) return false;
    const FVector origin = bounds.Get<FVector>(L"Origin");
    void* const math = R::FindClassDefaultObject(L"KismetMathLibrary");
    ParamFrame inverse(math ? R::FindDispatchFunctionCached(R::ClassOf(math), L"InverseTransformLocation") : nullptr);
    if (!inverse.valid() || !inverse.SetRaw(L"T", &xf, sizeof(xf)) || !inverse.Set<FVector>(L"Location", origin) ||
        !Call(math, inverse))
        return false;
    out = inverse.Get<FVector>(L"ReturnValue");
    return true;
}

}  // namespace

void* SpawnAttached(void* component, void* emitterTemplate, const FVector& place, const FRotator& turn,
                    const FVector& scale) {
    void* const statics = R::FindClassDefaultObject(profile::name::GameplayStaticsClass);
    if (!component || !emitterTemplate || !statics) return nullptr;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(statics), L"SpawnEmitterAttached"));
    if (!f.valid()) return nullptr;
    f.Set<void*>(L"EmitterTemplate", emitterTemplate);
    f.Set<void*>(L"AttachToComponent", component);
    f.SetRaw(L"Location", &place, sizeof(place));
    f.SetRaw(L"Rotation", &turn, sizeof(turn));
    f.SetRaw(L"Scale", &scale, sizeof(scale));
    f.Set<uint8_t>(L"LocationType", 0);   // EAttachLocation::KeepRelativeOffset
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);  // EPSCPoolMethod::None
    f.Set<bool>(L"bAutoActivate", true);
    return Call(statics, f) ? f.Get<void*>(L"ReturnValue") : nullptr;
}

void* SpawnAttachedAtBoundsCentre(void* actor, void* emitterTemplate) {
    void* const root = actor ? engine::RootComponentOf(actor) : nullptr;
    FVector at{};
    if (!root || !emitterTemplate || !BoundsCentreLocal(root, at)) return nullptr;
    return SpawnAttached(root, emitterTemplate, at, FRotator{}, FVector{1.f, 1.f, 1.f});
}

bool Deactivate(void* emitterComponent) {
    ParamFrame f(emitterComponent ? R::FindDispatchFunctionCached(R::ClassOf(emitterComponent), L"Deactivate") : nullptr);
    return f.valid() && Call(emitterComponent, f);
}

}  // namespace ue_wrap::emitter
