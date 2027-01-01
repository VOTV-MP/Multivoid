// ue_wrap/actors/furfur.cpp -- see ue_wrap/actors/furfur.h.

#include "ue_wrap/actors/furfur.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

namespace ue_wrap::furfur {
namespace {

namespace R = reflection;

void* g_cls = nullptr;
int32_t g_offVis = -1;
int32_t g_offHidden = -1;
int32_t g_offMesh = -1, g_offSeebox = -1, g_offTimer = -1, g_offMaxTimer = -1, g_offNoRifle = -1, g_offOneTime = -1;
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
            UE_LOGE("furfur: wendussy_C's vis timeline or bHidden did not resolve -- a guest's copy shows and fades "
                    "nothing");
        }
        return false;
    }
    g_offMesh = R::FindPropertyOffset(cls, L"skeletalMesh");
    g_offSeebox = R::FindPropertyOffset(cls, L"seebox");
    g_offTimer = R::FindPropertyOffset(cls, L"timer");
    g_offMaxTimer = R::FindPropertyOffset(cls, L"maxTimer");
    if (!R::FindBoolProperty(cls, L"noNeedRifle", g_offNoRifle, g_maskNoRifle)) g_offNoRifle = -1;
    if (!R::FindBoolProperty(cls, L"onetime", g_offOneTime, g_maskOneTime)) g_offOneTime = -1;
    g_cls = cls;
    UE_LOGI("furfur: resolved wendussy_C=%p vis@0x%04X mesh@0x%04X seebox@0x%04X timer@0x%04X maxTimer@0x%04X "
            "noNeedRifle@0x%04X", cls, g_offVis, g_offMesh, g_offSeebox, g_offTimer, g_offMaxTimer, g_offNoRifle);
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

bool SetOneTime(void* actor) {
    if (!IsFurfur(actor) || g_offOneTime < 0) return false;
    *(static_cast<uint8_t*>(actor) + g_offOneTime) |= g_maskOneTime;
    return true;
}

bool ShowTo(void* actor, void* player) {
    if (!IsFurfur(actor) || !R::IsLive(actor) || !player) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), L"SetOwner"));
    return f.valid() && f.Set<void*>(L"NewOwner", player) && Call(actor, f);
}

bool AppearAt(void* actor, const FVector& at, float yaw) {
    if (!IsFurfur(actor) || !R::IsLive(actor)) return false;
    engine::SetActorLocation(actor, at);
    engine::SetActorRotation(actor, FRotator{0.f, yaw, 0.f});
    return RunNoArgs(actor, L"appear");
}

bool EndShowing(void* actor) {
    if (!IsFurfur(actor) || g_offTimer < 0 || g_offMaxTimer < 0) return false;
    char* const at = static_cast<char*>(actor);
    *reinterpret_cast<float*>(at + g_offTimer) = *reinterpret_cast<const float*>(at + g_offMaxTimer);
    return true;
}

bool ViewPoint(void* actor, FVector& out) {
    if (!IsFurfur(actor) || !R::IsLive(actor)) return false;
    void* const box = Member(actor, g_offSeebox);
    return box && engine::TryGetComponentLocation(box, out);
}

void* AnimOf(void* actor) {
    if (!IsFurfur(actor) || !R::IsLive(actor)) return nullptr;
    void* const mesh = Member(actor, g_offMesh);
    if (!mesh) return nullptr;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(mesh), L"GetAnimInstance"));
    return f.valid() && Call(mesh, f) ? f.Get<void*>(L"ReturnValue") : nullptr;
}

void* Graph(void* actor) {
    return IsFurfur(actor) ? R::FindDispatchFunctionCached(R::ClassOf(actor), L"ExecuteUbergraph_wendussy") : nullptr;
}

bool Tune(void* actor, float chance, float delay, float maxTimer) {
    if (!IsFurfur(actor)) return false;
    const int32_t offChance = R::FindPropertyOffset(g_cls, L"chance");
    const int32_t offDelay = R::FindPropertyOffset(g_cls, L"delay");
    if (offChance < 0 || offDelay < 0 || g_offMaxTimer < 0) return false;
    char* const at = static_cast<char*>(actor);
    *reinterpret_cast<float*>(at + offChance) = chance;
    *reinterpret_cast<float*>(at + offDelay) = delay;
    *reinterpret_cast<float*>(at + g_offMaxTimer) = maxTimer;
    return true;
}

bool Radius(void* actor, FVector& out) {
    if (!IsFurfur(actor)) return false;
    const int32_t off = R::FindPropertyOffset(g_cls, L"radius");
    if (off < 0) return false;
    out = *reinterpret_cast<const FVector*>(static_cast<const char*>(actor) + off);
    return true;
}

bool SetRadius(void* actor, const FVector& radius) {
    if (!IsFurfur(actor)) return false;
    const int32_t off = R::FindPropertyOffset(g_cls, L"radius");
    if (off < 0) return false;
    *reinterpret_cast<FVector*>(static_cast<char*>(actor) + off) = radius;
    return true;
}

bool AnimLookAt(void* actor, FVector& out) {
    void* const anim = AnimOf(actor);
    if (!anim) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(anim), L"lookAt");
    if (off < 0) return false;
    out = *reinterpret_cast<const FVector*>(static_cast<const char*>(anim) + off);
    return true;
}

}  // namespace ue_wrap::furfur
