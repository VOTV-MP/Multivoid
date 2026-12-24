// ue_wrap/engine/camera_fade.cpp -- see ue_wrap/engine/camera_fade.h.

#include "ue_wrap/engine/camera_fade.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/world/world_singleton.h"

namespace ue_wrap::engine {
namespace {

namespace R = reflection;
namespace P = profile;

}  // namespace

bool FadeInFromBlack(float seconds) {
    void* const pcm = world_singleton::Find(P::name::PlayerCameraManagerClass);
    if (!pcm || !R::IsLive(pcm)) {
        UE_LOGW("camera_fade: no live PlayerCameraManager -- no fade");
        return false;
    }
    void* const cls = R::ClassOf(pcm);
    void* const setFn = R::FindDispatchFunctionCached(cls, L"SetManualCameraFade");
    void* const startFn = R::FindDispatchFunctionCached(cls, L"StartCameraFade");
    ParamFrame set(setFn);
    ParamFrame start(startFn);
    const FLinearColor black{0.f, 0.f, 0.f, 1.f};
    const int32_t colorSize = static_cast<int32_t>(sizeof(black));
    // Both frames are filled whole before either call is made; a parameter of another name or size stops here.
    const bool ready =
        set.valid() && start.valid() && R::FindParamSize(setFn, L"Color") == colorSize &&
        R::FindParamSize(startFn, L"Color") == colorSize && set.Set(L"InFadeAmount", 1.f) &&
        set.Set(L"Color", black) && set.Set(L"bInFadeAudio", false) && start.Set(L"FromAlpha", 1.f) &&
        start.Set(L"ToAlpha", 0.f) && start.Set(L"Duration", seconds) && start.Set(L"Color", black) &&
        start.Set(L"bShouldFadeAudio", false) && start.Set(L"bHoldWhenFinished", false);
    if (!ready) {
        UE_LOGW("camera_fade: the camera manager's fade calls do not fit (set=%p start=%p) -- no fade", setFn, startFn);
        return false;
    }
    if (!Call(pcm, set) || !Call(pcm, start)) {
        // The black set by hand has nothing to end it without the timed call, so it is taken back off.
        set.Set(L"InFadeAmount", 0.f);
        const bool cleared = Call(pcm, set);
        UE_LOGW("camera_fade: a fade call faulted -- the black set by hand cleared=%d", cleared ? 1 : 0);
        return false;
    }
    return true;
}

}  // namespace ue_wrap::engine
