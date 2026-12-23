// ue_wrap/actors/kerfur_hold.cpp -- see ue_wrap/actors/kerfur_hold.h.

#include "ue_wrap/actors/kerfur_hold.h"

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cstdint>

namespace ue_wrap::kerfur_hold {
namespace {

namespace R = ue_wrap::reflection;

// An object field declared on kerfurOmega_C: its offset is every skin's, so `off` is resolved once. False when absent.
bool ReadObject(void* omega, const wchar_t* field, int32_t& off, void*& out) {
    out = nullptr;
    if (!ue_wrap::kerfur::IsKerfurActor(omega)) return false;
    if (off == -2) off = R::FindPropertyOffset(R::ClassOf(omega), field);
    if (off < 0) return false;
    void* const v = *reinterpret_cast<void**>(static_cast<uint8_t*>(omega) + off);
    if (v && R::IsLive(v)) out = v;
    return true;
}

}  // namespace

bool ReadHeld(void* omega, void*& held) {
    static int32_t sOff = -2;
    return ReadObject(omega, L"holdObject", sOff, held);
}

void* GrabPivot(void* omega) {
    static int32_t sOff = -2;
    void* pivot = nullptr;
    ReadObject(omega, L"grabPivot", sOff, pivot);
    return pivot;
}

bool CallDropObject(void* omega) {
    if (!ue_wrap::kerfur::IsKerfurActor(omega)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(omega), L"dropObject");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(omega, f);
}

bool CallGrabAnimation(void* omega, bool raise) {
    if (!ue_wrap::kerfur::IsKerfurActor(omega)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(omega), L"grabAnimation");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<bool>(L"forward", raise) && ue_wrap::Call(omega, f);
}

bool FollowHands(void* omega) {
    static int32_t sOne = -2, sTwo = -2, sAnim = -2;
    void *one = nullptr, *two = nullptr, *anim = nullptr;
    ReadObject(omega, L"grabPivot1", sOne, one);
    ReadObject(omega, L"grabPivot2", sTwo, two);
    ReadObject(omega, L"anim", sAnim, anim);
    void* const pivot = GrabPivot(omega);
    FVector a{}, b{};
    if (!pivot || !one || !two || !ue_wrap::engine::TryGetComponentLocation(one, a) ||
        !ue_wrap::engine::TryGetComponentLocation(two, b))
        return false;
    const FVector mid{(a.X + b.X) * 0.5f, (a.Y + b.Y) * 0.5f, (a.Z + b.Z) * 0.5f};
    if (anim) {
        // Each skin may bring its own animation class, so the offset goes with the class it was read from.
        static void* sClass = nullptr;
        static int32_t sLoc = -1;
        if (void* const cls = R::ClassOf(anim); cls != sClass) {
            sClass = cls;
            sLoc = R::FindPropertyOffset(cls, L"grabLoc");
        }
        if (sLoc >= 0) *reinterpret_cast<FVector*>(static_cast<uint8_t*>(anim) + sLoc) = mid;
    }
    return ue_wrap::engine::SetComponentWorldLocation(pivot, mid);
}

}  // namespace ue_wrap::kerfur_hold
