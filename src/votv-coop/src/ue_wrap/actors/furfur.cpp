// ue_wrap/actors/furfur.cpp -- see ue_wrap/actors/furfur.h.

#include "ue_wrap/actors/furfur.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

namespace ue_wrap::furfur {
namespace {

namespace R = reflection;

void* g_cls = nullptr;
int32_t g_offVis = -1;
int32_t g_offHidden = -1;
int32_t g_offMesh = -1, g_offAudio = -1, g_offRadar = -1, g_offNoRifle = -1, g_offOneTime = -1;
uint8_t g_maskNoRifle = 0, g_maskOneTime = 0;
uint8_t g_maskHidden = 0;
bool g_failSaid = false;

bool RunNoArgs(void* obj, const wchar_t* fn) {
    void* const f = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fn) : nullptr;
    ParamFrame frame(f);
    return frame.valid() && Call(obj, frame);
}

void* Member(void* actor, int32_t off) {
    if (off < 0) return nullptr;
    void* const m = *reinterpret_cast<void**>(static_cast<char*>(actor) + off);
    return m && R::IsLive(m) ? m : nullptr;
}

}  // namespace

bool EnsureResolved() {
    if (g_cls) return true;
    void* const cls = object_index::ClassByName(L"wendussy_C");
    if (!cls) return false;
    g_offVis = R::FindPropertyOffset(cls, L"vis");
    if (!R::FindBoolProperty(cls, L"bHidden", g_offHidden, g_maskHidden)) g_offHidden = -1;
    if (g_offVis < 0 || g_offHidden < 0) {
        if (!g_failSaid) {
            g_failSaid = true;
            UE_LOGE("furfur: wendussy_C's vis timeline or bHidden did not resolve -- a client's sighting fades nothing");
        }
        return false;
    }
    g_offMesh = R::FindPropertyOffset(cls, L"skeletalMesh");
    g_offAudio = R::FindPropertyOffset(cls, L"audio");
    g_offRadar = R::FindPropertyOffset(cls, L"radarPoint");
    if (!R::FindBoolProperty(cls, L"noNeedRifle", g_offNoRifle, g_maskNoRifle)) g_offNoRifle = -1;
    if (!R::FindBoolProperty(cls, L"onetime", g_offOneTime, g_maskOneTime)) g_offOneTime = -1;
    g_cls = cls;
    UE_LOGI("furfur: resolved wendussy_C=%p vis@0x%04X mesh@0x%04X audio@0x%04X radar@0x%04X noNeedRifle@0x%04X", cls,
            g_offVis, g_offMesh, g_offAudio, g_offRadar, g_offNoRifle);
    return true;
}

bool IsFurfur(void* obj) {
    if (!obj || !EnsureResolved()) return false;
    void* const cls = R::ClassOf(obj);
    return cls && R::IsDescendantOfAny(cls, &g_cls, 1);
}

bool WasSeen(void* actor) {
    if (!IsFurfur(actor) || !R::IsLive(actor)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), L"WasRecentlyRendered"));
    if (!f.valid() || !f.Set<float>(L"Tolerance", 0.1f) || !Call(actor, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

bool IsHidden(void* actor) {
    if (!IsFurfur(actor)) return false;
    return (*(static_cast<const uint8_t*>(actor) + g_offHidden) & g_maskHidden) != 0;
}

bool IsDrawnHere(void* actor) {
    if (!IsFurfur(actor) || !R::IsLive(actor)) return false;
    void* const mesh = Member(actor, g_offMesh);
    if (!mesh) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(mesh), L"IsVisible"));
    return f.valid() && Call(mesh, f) && f.Get<bool>(L"ReturnValue");
}

bool Fade(void* actor) {
    if (!IsFurfur(actor) || !R::IsLive(actor)) return false;
    void* const vis = Member(actor, g_offVis);
    return vis && RunNoArgs(vis, L"ReverseFromEnd");
}

bool Vanish(void* actor) { return IsFurfur(actor) && R::IsLive(actor) && RunNoArgs(actor, L"disappear"); }

bool NeedsNoRifle(void* actor) {
    if (!IsFurfur(actor) || g_offNoRifle < 0) return false;
    return (*(static_cast<const uint8_t*>(actor) + g_offNoRifle) & g_maskNoRifle) != 0;
}

bool IsOneTime(void* actor) {
    if (!IsFurfur(actor) || g_offOneTime < 0) return false;
    return (*(static_cast<const uint8_t*>(actor) + g_offOneTime) & g_maskOneTime) != 0;
}

bool SetSeenHere(void* actor, bool seen) {
    if (!IsFurfur(actor) || !R::IsLive(actor)) return false;
    bool ok = false;
    if (void* const mesh = Member(actor, g_offMesh)) {
        ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(mesh), L"SetVisibility"));
        ok = f.valid() && f.Set<bool>(L"bNewVisibility", seen) && f.Set<bool>(L"bPropagateToChildren", true) &&
             Call(mesh, f);
    }
    if (!seen) {
        if (void* const audio = Member(actor, g_offAudio)) RunNoArgs(audio, L"Deactivate");
        if (void* const radar = Member(actor, g_offRadar)) {
            int32_t off = -1;
            uint8_t mask = 0;
            if (R::FindBoolProperty(R::ClassOf(radar), L"active", off, mask) && off >= 0)
                static_cast<uint8_t*>(radar)[off] &= static_cast<uint8_t>(~mask);
        }
    }
    return ok;
}

bool AppearAt(void* actor, const FVector& at, float yaw) {
    if (!IsFurfur(actor) || !R::IsLive(actor)) return false;
    engine::SetActorLocation(actor, at);
    engine::SetActorRotation(actor, FRotator{0.f, yaw, 0.f});
    return RunNoArgs(actor, L"appear");
}

}  // namespace ue_wrap::furfur
