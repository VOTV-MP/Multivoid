// ue_wrap/engine/body_contacts.cpp -- see ue_wrap/engine/body_contacts.h.

#include "ue_wrap/engine/body_contacts.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

// ECollisionEnabled.
constexpr uint8_t kNone = 0, kQueryOnly = 1, kPhysicsOnly = 2, kQueryAndPhysics = 3;

uint64_t g_renewals = 0;  // game thread
bool     g_off = false;

// UPrimitiveComponent's BodyInstance: its collision byte and its hit-event bit, from the component's start.
struct Layout {
    int32_t collision = -1;
    int32_t notify = -1;
    uint8_t notifyMask = 0;
    bool    ok = false;
};

const Layout& BodyLayout() {
    static const Layout s_layout = [] {
        Layout l;
        void* const cls = R::FindClass(P::name::PrimitiveComponentClass);
        void* const body = cls ? R::PropertyInnerStruct(cls, L"BodyInstance") : nullptr;
        const int32_t at = cls ? R::FindPropertyOffset(cls, L"BodyInstance") : -1;
        const int32_t collision = body ? R::FindPropertyOffset(body, L"CollisionEnabled") : -1;
        int32_t notify = -1;
        if (at >= 0 && collision >= 0 && R::FindBoolProperty(body, L"bNotifyRigidBodyCollision", notify, l.notifyMask) &&
            notify >= 0 && l.notifyMask) {
            l.collision = at + collision;
            l.notify = at + notify;
            l.ok = true;
        } else {
            UE_LOGE("body_contacts: the body's settings did not resolve (BodyInstance@%d CollisionEnabled@%d hit events@%d) -- "
                    "a body switched on beside a moving one may fall through it", at, collision, notify);
        }
        return l;
    }();
    return s_layout;
}

bool IsSkeletal(void* component) {
    static void* const s_skinned = R::FindClass(P::name::SkinnedMeshComponentClass);
    return !s_skinned || R::IsDescendantOfAny(R::ClassOf(component), &s_skinned, 1);
}

// What the engine answers for the component's collision, or -1. Asked here and not through engine_attach, which includes
// engine_physics, whose simulate setter calls this file.
int CollisionNow(void* component) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(component), L"GetCollisionEnabled");
    ParamFrame f(fn);
    return fn && f.valid() && Call(component, f) ? f.Get<uint8_t>(L"ReturnValue") : -1;
}

// The one engine call that writes the settings into the shapes and changes nothing else: the hit-event flag, turned over.
bool SetHitEvents(void* component, bool on) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(component), L"SetNotifyRigidBodyCollision");
    ParamFrame f(fn);
    return fn && f.valid() && f.Set<bool>(L"bNewNotifyRigidBodyCollision", on) && Call(component, f);
}

}  // namespace

bool RenewContactPairs(void* component) {
    UE_ASSERT_GAME_THREAD("body_contacts::RenewContactPairs");
    if (g_off || !component || !R::IsLive(component) || IsSkeletal(component)) return false;
    // The engine's answer folds in the actor's own collision flag: off there, the shapes are out already.
    const int now = CollisionNow(component);
    if (now != kPhysicsOnly && now != kQueryAndPhysics) return false;
    const Layout& l = BodyLayout();
    if (!l.ok) return false;
    auto* const base = static_cast<uint8_t*>(component);
    uint8_t& collision = base[l.collision];
    if (collision != now) return false;
    const bool hits = (base[l.notify] & l.notifyMask) != 0;
    // The byte is written past its setter, which would destroy the whole body and make another. It is wrong between the two
    // calls: a reader there would take the body for one without physics. Nothing of the game or ours runs in between: both calls
    // are made here, on the game thread. Each asks for the overlaps anew; with queries on in both they are what they were.
    collision = now == kQueryAndPhysics ? kQueryOnly : kNone;
    const bool out = SetHitEvents(component, !hits);
    collision = static_cast<uint8_t>(now);
    const bool in = SetHitEvents(component, hits);
    if (out && in) {
        ++g_renewals;
        return true;
    }
    UE_LOGE("body_contacts: %p's shapes were not taken out and put back (out=%d in=%d)", component, out ? 1 : 0, in ? 1 : 0);
    return false;
}

uint64_t ContactRenewals() { return g_renewals; }

void SetContactRenewalsOff(bool off) { g_off = off; }

}  // namespace ue_wrap::engine
