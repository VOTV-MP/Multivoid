// coop/dev/erie_drill_world.cpp -- what the Erie drill's arms read of the world and lay into it: the counts of the Erie
// family, the mirror an element id names, the two roles' start gates, the layings and the host's own feed. See
// coop/dev/erie_drill.h. Game thread.

#include "erie_drill_detail.h"

#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/prop.h"  // PropFamily
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <vector>

namespace coop::dev::erie_drill::detail {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;

namespace {

constexpr uint8_t kStateEating = 2;   // eriePlushLive_C's `state` while it eats
constexpr float kOpenCm = 600.f;      // the room an open place has to every side, at a player's eyes
constexpr float kOpenBallCm = 25.f;   // the ball swept over it: a carried drag and its swing
constexpr float kEyeUpCm = 155.f;     // a standing player's eyes above the ground
constexpr float kLayUpCm = 90.f;      // a laid prop's height above it, a player's centre
constexpr float kOpenRingCm = 500.f;  // the rings about the player that are looked at, one beyond the other
constexpr int kOpenRings = 8;
constexpr int kOpenSides = 16;
constexpr float kTwoPi = 6.2831853f;

// To how many of kOpenSides sides of `eye` no static thing stands within kOpenCm.
int FreeSides(void* me, const ue_wrap::FVector& eye) {
    static constexpr uint8_t kStatic[] = {0};   // WorldStatic: what a drag's own tick traces against
    int clear = 0;
    for (int i = 0; i < kOpenSides; ++i) {
        const float a = kTwoPi * static_cast<float>(i) / kOpenSides;
        const ue_wrap::FVector to{eye.X + std::cos(a) * kOpenCm, eye.Y + std::sin(a) * kOpenCm, eye.Z};
        ue_wrap::trace::Hit hit{};
        if (ue_wrap::trace::SphereHitForObjects(me, eye, to, kOpenBallCm, kStatic, 1, nullptr, 0, &hit) && !hit.blocked) ++clear;
    }
    return clear;
}

// An actor of `cls` spawned at that place from the local player, cm along the world's X and Y.
void* LayAt(void* cls, float ahead, float aside) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!cls || !me || !E::TryGetActorLocation(me, at)) return nullptr;
    at.X += ahead;
    at.Y += aside;
    return E::SpawnActor(cls, at);
}

}  // namespace

Counted CountOf(const wchar_t* const* classes, size_t n) {
    Counted c;
    for (size_t k = 0; k < n; ++k) {
        void* found[64];
        const int got = ue_wrap::world_instances::Find(classes[k], found, 64);
        for (int i = 0; i < got; ++i) {
            ++c.all;
            const EL::ElementId e = EL::Registry::Get().EidForActor(found[i]);
            if (e == EL::kInvalidId) {
                ++c.unnamed;
                continue;
            }
            c.eid = static_cast<uint32_t>(e);
        }
    }
    return c;
}

Counted CountLiving() { return CountOf(kLiving, sizeof(kLiving) / sizeof(kLiving[0])); }
void* TheLiving() {
    for (const wchar_t* cls : kLiving) {
        void* found = nullptr;
        if (ue_wrap::world_instances::Find(cls, &found, 1) > 0) return found;
    }
    return nullptr;
}
Counted CountDrags() { return CountOf(kDrags, sizeof(kDrags) / sizeof(kDrags[0])); }

int CountClass(const wchar_t* cls) {
    void* found[64];
    return ue_wrap::world_instances::Find(cls, found, 64);
}

void* MirrorOf(uint32_t eid, EL::ElementType type) {
    return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), type);
}

bool HostMayStart(coop::net::Session& s) {
    return coop::host_world_settle::Settled() && s.IsSlotWorldReady(kSlot) &&
           coop::prop_snapshot::IsBracketClosed(kSlot) && !coop::join_window_baseline::IsLateWindowOpen(kSlot);
}

bool ClientMayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void* PropClass(const wchar_t* cls) {
    namespace CR = ue_wrap::class_resolve;
    return CR::ResolveClass(cls, ue_wrap::prop::PropFamily(), CR::Load::Immediate).cls;
}

void* LayProp(const wchar_t* cls) { return LayAt(PropClass(cls), kAheadCm, 0.f); }

void* LayPropAt(const wchar_t* cls, float ahead, float aside) { return LayAt(PropClass(cls), ahead, aside); }

void* LayPropInTheOpen(const wchar_t* cls) {
    void* const me = coop::players::Registry::Get().Local();
    void* const prop = PropClass(cls);
    ue_wrap::FVector at{};
    if (!prop || !me || !E::TryGetActorLocation(me, at)) return nullptr;
    Fact("the host's own place is free to %d of %d sides",
         FreeSides(me, ue_wrap::FVector{at.X, at.Y, at.Z - kLayUpCm + kEyeUpCm}), kOpenSides);
    for (int ring = 1; ring <= kOpenRings; ++ring) {
        for (int i = 0; i < kOpenSides; ++i) {
            const float a = kTwoPi * static_cast<float>(i) / kOpenSides, cm = kOpenRingCm * static_cast<float>(ring);
            const ue_wrap::FVector want{at.X + std::cos(a) * cm, at.Y + std::sin(a) * cm, at.Z};
            ue_wrap::FVector ground{};
            std::vector<ue_wrap::FVector> route;
            if (!E::ProjectToNav(me, want, ue_wrap::FVector{100.f, 100.f, 500.f}, &ground) ||
                FreeSides(me, ue_wrap::FVector{ground.X, ground.Y, ground.Z + kEyeUpCm}) < kOpenSides ||
                !E::FindNavPath(me, at, ground, route) || route.empty() ||
                std::hypot(route.back().X - ground.X, route.back().Y - ground.Y) > kLayUpCm)
                continue;
            Fact("open ground %.0f cm from the host, at (%.0f, %.0f, %.0f)", cm, ground.X, ground.Y, ground.Z);
            return E::SpawnActor(prop, ue_wrap::FVector{ground.X, ground.Y, ground.Z + kLayUpCm});
        }
    }
    return nullptr;
}

void* ObjectOf(void* obj, const wchar_t* property) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), property) : -1;
    return off < 0 ? nullptr : *reinterpret_cast<void**>(static_cast<uint8_t*>(obj) + off);
}

float FloatOf(void* obj, const wchar_t* property) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), property) : -1;
    return off < 0 ? -1.f : *reinterpret_cast<float*>(static_cast<uint8_t*>(obj) + off);
}

bool BoolOf(void* obj, const wchar_t* property) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), property, off, mask)) return false;
    return (static_cast<uint8_t*>(obj)[off] & mask) != 0;
}

bool Eating(void* erie) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(erie), L"state");
    return off >= 0 && static_cast<uint8_t*>(erie)[off] == kStateEating;
}

// A drag's own tick turns it into a live Erie on the ground or wall it meets (erieDrag_C ReceiveTick); stopped, it stays
// the drag the arms lay.
void* LayDrag() {
    void* const drag =
        LayAt(ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/misc/erieDrag.erieDrag_C"), kAheadCm, 0.f);
    return drag && E::SetActorTickEnabled(drag, false) ? drag : nullptr;
}

const char* HostFeeds(void* erie, bool& eaten) {
    eaten = false;
    if (!coop::dev::drill_hand::TakeIntoHandNow(L"cheese", L"prop_food_cheese_C"))
        return "a cheese did not come into the host's hand";
    void* const cheese = coop::hand_carry::LocalHeld();
    if (!cheese) return "the host's hand reads empty after the take";
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(erie), L"playerUsedOn"));
    if (!pf.valid()) return "the Erie has no playerUsedOn";
    pf.Set<void*>(L"player", coop::players::Registry::Get().Local());
    pf.Set<void*>(L"holdObject", cheese);
    if (!ue_wrap::Call(erie, pf)) return "the Erie's playerUsedOn did not run";
    eaten = !R::IsLive(cheese);
    return nullptr;
}

}  // namespace coop::dev::erie_drill::detail
