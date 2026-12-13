#include "ue_wrap/devices/fun_gun.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstring>

namespace ue_wrap::fun_gun {
namespace {

bool ReadView(void* actor, const wchar_t* function, FVector& location, FRotator& rotation) {
    if (!actor) return false;
    namespace R = reflection;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(actor), function);
    if (!fn || R::FindParamSize(fn, L"OutLocation") != sizeof(location) ||
        R::FindParamSize(fn, L"OutRotation") != sizeof(rotation)) return false;
    ParamFrame frame(fn);
    return Call(actor, frame) && frame.GetRaw(L"OutLocation", &location, sizeof(location)) &&
           frame.GetRaw(L"OutRotation", &rotation, sizeof(rotation));
}

}  // namespace

void* MuzzleComponent(void* gun) {
    if (!gun) return nullptr;
    static reflection::InstanceOffset muzzle{L"muzzle"};
    const int32_t offset = muzzle.Of(gun);
    if (offset < 0) return nullptr;
    void* component = nullptr;
    std::memcpy(&component, static_cast<const uint8_t*>(gun) + offset, sizeof(component));
    return component && reflection::IsLive(component) ? component : nullptr;
}

bool ReadGunView(void* gun, FVector& location, FRotator& rotation) {
    return ReadView(gun, L"getView", location, rotation);
}

bool ReadEyeView(void* actor, FVector& location, FRotator& rotation) {
    return ReadView(actor, L"GetActorEyesViewPoint", location, rotation);
}

bool ReadMuzzleView(void* gun, FVector& location, FRotator& rotation) {
    void* component = MuzzleComponent(gun);
    return component && engine::TryGetComponentLocation(component, location) &&
           engine::TryGetComponentWorldRotation(component, rotation);
}

}  // namespace ue_wrap::fun_gun
