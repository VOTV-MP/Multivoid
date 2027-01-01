// ue_wrap/engine/camera_shake.cpp -- see ue_wrap/engine/camera_shake.h.

#include "ue_wrap/engine/camera_shake.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

namespace ue_wrap::engine {

bool PlayWorldCameraShake(void* worldContext, void* shakeClass, const FVector& epicenter, float innerRadius,
                          float outerRadius, float falloff) {
    static void* sCdo = nullptr;
    static void* sFn = nullptr;
    if (!sCdo) sCdo = reflection::FindClassDefaultObject(profile::name::GameplayStaticsClass);
    if (!sFn && sCdo) sFn = reflection::FindFunction(reflection::ClassOf(sCdo), L"PlayWorldCameraShake");
    if (!worldContext || !shakeClass || !sCdo || !sFn) return false;
    ParamFrame f(sFn);
    return f.Set<void*>(L"WorldContextObject", worldContext) && f.Set<void*>(L"Shake", shakeClass) &&
           f.SetRaw(L"Epicenter", &epicenter, sizeof(epicenter)) && f.Set<float>(L"InnerRadius", innerRadius) &&
           f.Set<float>(L"OuterRadius", outerRadius) && f.Set<float>(L"Falloff", falloff) &&
           f.Set<bool>(L"bOrientShakeTowardsEpicenter", false) && Call(sCdo, f);
}

}  // namespace ue_wrap::engine
