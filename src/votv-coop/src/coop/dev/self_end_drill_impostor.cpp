// coop/dev/self_end_drill_impostor.cpp -- see coop/dev/self_end_drill.h: the guest's part of the impostor legs. It walks
// 60 m from the host, takes its copy of the impostor laid beside it, and in the far leg walks to a stand 52 m or more
// from that copy that sees it, looks at it, and at the host's word looks at the sky until it is rendered no more.
// FarPoint is the search for a walk's target, which the host-alone legs use too.

#include "self_end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/director/director.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <windows.h>

#include <cmath>
#include <memory>
#include <vector>

namespace coop::dev::self_end_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace CD = coop::director;

constexpr uint64_t kBoundMs = 120000;
constexpr float    kRadii[] = {5500.f, 6000.f, 6500.f, 7000.f, 7500.f, 9000.f};
// The director puts a walker down up to 10 m of route short of its goal: a stand this much past the limit is far enough
// already there, with no last metres to walk.
constexpr float    kPlacedShortCm = 1000.f;
// Farther from the impostor than this the guest is not in its world any more.
constexpr float    kLostCm = 20000.f;
constexpr int      kDirections = 16;
constexpr int      kPerCall = 4;  // each candidate costs a nav path and a trace
constexpr int      kCandidates = kDirections * static_cast<int>(sizeof(kRadii) / sizeof(kRadii[0]));

enum class Step : uint8_t { Idle, Apart, ApartWalk, Copy, View, ViewWalk, Looking, Away };

Step     g_step = Step::Idle;
Leg      g_leg = Leg::Near;
uint64_t g_since = 0;
uint32_t g_eid = 0;
std::shared_ptr<CD::BackgroundWalk> g_walk;
FarSearch g_search;  // the step's

void Go(Step step) {
    g_step = step;
    g_since = ::GetTickCount64();
    g_search = FarSearch{};
}

bool Late() { return ::GetTickCount64() - g_since > kBoundMs; }

void Fail(Why why) {
    Send(Word::kInvalid, static_cast<uint32_t>(why));
    ImpostorGuestReset();
}

void* Copy() {
    EL::Element* const el = EL::Registry::Get().Get(static_cast<EL::ElementId>(g_eid));
    return el && el->IsMirror() ? el->GetActor() : nullptr;
}

float FromHost(void* me) {
    void* const host = PuppetOf(0);
    Vec a{}, b{};
    if (!host || !E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(host, b)) return -1.f;
    return Dist(a, b);
}

// The walk ended: 1 it arrived, 0 it still walks, -1 it failed.
int Walked() {
    const int state = g_walk->state.load();
    if (!state) return 0;
    g_walk.reset();
    return state == 1 ? 1 : -1;
}

// Whether something solid stands between `eye` and an impostor at `at`; `seer` is left out of the trace.
bool SightBlocked(void* seer, const Vec& eye, const Vec& at) {
    const Vec aim{at.X, at.Y, at.Z + 20.f};
    ue_wrap::trace::Hit hit;
    return !ue_wrap::trace::LineHitStatDyn(seer, eye, aim, &hit) || (hit.blocked && Dist(hit.point, aim) > 150.f);
}

// How far the guest stands from its copy, or -1 while it is nearer than the stand's limit.
float StandOff(const Vec& from) {
    void* const me = Me();
    Vec at{};
    if (!me || !E::TryGetActorLocation(me, at)) return -1.f;
    const float off = Dist(at, from);
    return off >= kStandCm ? off : -1.f;
}

}  // namespace

Found FarPoint(FarSearch& search, void* me, const Vec& around, float minCm, void* seeing, Vec& out) {
    Vec at{};
    if (!me || !E::TryGetActorLocation(me, at)) return Found::Searching;
    for (int tried = 0; tried < kPerCall && search.next < kCandidates; ++tried, ++search.next) {
        const float radius = kRadii[search.next / kDirections];
        const float a = static_cast<float>(search.next % kDirections) * (6.2831853f / kDirections);
        const Vec want{around.X + std::cos(a) * radius, around.Y + std::sin(a) * radius, around.Z};
        Vec nav{};
        std::vector<Vec> route;
        if (!E::ProjectToNav(me, want, {300.f, 300.f, 3000.f}, &nav) || Dist(nav, around) < minCm) {
            ++search.nav;
            continue;
        }
        if (!E::FindNavPath(me, at, nav, route) || route.empty() || Dist(route.back(), nav) > 300.f) {
            ++search.route;
            continue;
        }
        const Vec stand{nav.X, nav.Y, nav.Z + E::GetActorCharacterHalfHeight(me)};
        if (seeing && SightBlocked(seeing, {stand.X, stand.Y, stand.Z + 60.f}, around)) {
            ++search.sight;
            continue;
        }
        out = stand;
        return Found::Yes;
    }
    return search.next < kCandidates ? Found::Searching : Found::No;
}

std::string Refused(const FarSearch& search) {
    return std::string(Text(Why::NoView)) + ": nav=" + std::to_string(search.nav) +
           " route=" + std::to_string(search.route) + " sight=" + std::to_string(search.sight);
}

void ImpostorGuestReset() {
    if (g_walk) CD::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_step = Step::Idle;
    g_eid = 0;
}

void ImpostorGuestBegin(Leg leg) {
    ImpostorGuestReset();
    g_leg = leg;
    Go(Step::Apart);
}

void ImpostorGuestCopy(uint32_t eid) {
    g_eid = eid;
    Go(Step::Copy);
}

void ImpostorGuestLookAway() { Go(Step::Away); }

void ImpostorGuestTick() {
    void* const me = Me();
    if (!me || g_step == Step::Idle) return;
    Vec at{}, point{};
    switch (g_step) {
    case Step::Idle:
        return;
    case Step::Apart: {
        void* const host = PuppetOf(0);
        if (!host || !E::TryGetActorLocation(host, at)) {
            if (Late()) Fail(Why::NoFar);
            return;
        }
        if (FromHost(me) >= kApartCm + 300.f) {
            Send(Word::kFar);
            return Go(Step::Idle);
        }
        const Found found = FarPoint(g_search, me, at, kApartCm + 300.f, nullptr, point);
        if (found == Found::Searching) return;
        if (found == Found::No) return Fail(Why::NoFar);
        g_walk = CD::StartBackgroundWalk(point, kWalkGoalCm, 110);
        return Go(Step::ApartWalk);
    }
    case Step::ApartWalk: {
        const int walked = Walked();
        if (!walked) return;
        if (FromHost(me) < kApartCm) return Fail(Why::NoFar);
        Send(Word::kFar);
        return Go(Step::Idle);
    }
    case Step::Copy: {
        if (!Copy()) {
            if (Late()) Fail(Why::NoThing);
            return;
        }
        if (g_leg == Leg::Near) {
            Send(Word::kHave);
            return Go(Step::Idle);
        }
        return Go(Step::View);
    }
    case Step::View: {
        void* const imp = Copy();
        if (!imp || !E::TryGetActorLocation(imp, at)) return Fail(Why::NoThing);
        const Found found = FarPoint(g_search, me, at, kStandCm + kPlacedShortCm, imp, point);
        if (found == Found::Searching) return;
        if (found == Found::No) {
            const uint32_t counts = static_cast<uint32_t>(g_search.nav | (g_search.route << 7) | (g_search.sight << 14));
            Send(Word::kNoStand, counts);
            return Fail(Why::NoView);
        }
        g_walk = CD::StartBackgroundWalk(point, kWalkGoalCm, 110);
        return Go(Step::ViewWalk);
    }
    case Step::ViewWalk: {
        void* const imp = Copy();
        if (!imp || !E::TryGetActorLocation(imp, at)) return Fail(Why::NoThing);
        if (StandOff(at) > kLostCm) return Fail(Why::NoWalk);
        // Any place past the limit that sees it will do: the walk stops there, not at its last metre.
        if (StandOff(at) >= 0.f && !SightBlocked(me, E::GetCameraLocation(), at)) {
            CD::CancelBackgroundWalk(*g_walk);
            g_walk.reset();
            return Go(Step::Looking);
        }
        const int walked = Walked();
        if (!walked) return;
        if (StandOff(at) < 0.f) return Fail(Why::NoWalk);
        return Go(Step::Looking);
    }
    case Step::Looking: {
        void* const imp = Copy();
        if (!imp || !E::TryGetActorLocation(imp, at)) return Fail(Why::NoThing);
        bool rendered = false;
        AimAt({at.X, at.Y, at.Z + 20.f});
        const float off = StandOff(at);
        if (RenderedLately(imp, rendered) && rendered && off >= 0.f) {
            Send(Word::kLooking, static_cast<uint32_t>(off / 100.f));  // metres
            return Go(Step::Idle);
        }
        if (Late()) Fail(Why::NoRender);
        return;
    }
    case Step::Away: {
        void* const imp = Copy();
        bool rendered = true;
        AimSky();
        if (imp && RenderedLately(imp, rendered) && !rendered) {
            Send(Word::kAway);
            return Go(Step::Idle);
        }
        if (Late()) Fail(Why::NoAim);
        return;
    }
    }
}

}  // namespace coop::dev::self_end_drill::detail
