// coop/dev/voice_engine_drill_walk.cpp -- the voice engine drill's walk: the bearing the host is walked along and the director's walk itself.
//
// The host is walked with the bot director (the human-input seam, never a teleport) along one bearing from the speaker's puppet, to a point
// at 40% of the voice range and one at 125% of it. A bearing is judged by the NavMesh: each point projects onto it near its distance, and a
// ROUTE reaches the first from where the host stands and the second from the first (RouteInLegs, the reachable-standpoint question every
// drill asks: a projection alone says only that the mesh has a polygon there). One bearing is judged per call: a route is up to 16 path
// queries. See coop/dev/voice_engine_drill.h.

#include "voice_engine_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <cmath>
#include <memory>

namespace coop::dev::voice_engine_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace DR = coop::director;

constexpr int    kBearings = 16;
constexpr double kInFraction = 0.4;
constexpr double kOutFraction = 1.25;
constexpr float  kReachCm = 150.f;
constexpr int    kWalkDeadlineS = 120;

int g_nextBearing = 0;
std::shared_ptr<DR::BackgroundWalk> g_walk;

}  // namespace

PlanState PlanStep(void* player, void* emitter, double rangeCm, Plan& plan) {
    if (g_nextBearing >= kBearings) return PlanState::None;
    ue_wrap::FVector puppet{}, host{};
    if (!E::TryGetActorLocation(emitter, puppet) || !E::TryGetActorLocation(player, host)) return PlanState::Searching;
    constexpr double kTwoPi = 6.283185307179586;
    const double angle = kTwoPi * g_nextBearing / kBearings;
    const int deg = static_cast<int>(angle * 180.0 / 3.14159265358979);
    ++g_nextBearing;
    const double fractions[2] = {kInFraction, kOutFraction};
    ue_wrap::FVector goals[2]{};
    ue_wrap::FVector from = host;
    for (int i = 0; i < 2; ++i) {
        const double reach = rangeCm * fractions[i];
        const ue_wrap::FVector point{static_cast<float>(puppet.X + std::cos(angle) * reach),
                                     static_cast<float>(puppet.Y + std::sin(angle) * reach), puppet.Z};
        if (!E::ProjectToNav(player, point, ue_wrap::FVector{500.f, 500.f, 1000.f}, &goals[i])) {
            Info("bearing %d deg: no NavMesh point near %.0f%% of the range", deg, fractions[i] * 100.0);
            return PlanState::Searching;
        }
        const double flat = std::hypot(goals[i].X - puppet.X, goals[i].Y - puppet.Y);
        if (std::fabs(flat - reach) > 0.25 * reach + 200.0) {   // the projection dragged the point off its distance
            Info("bearing %d deg: the NavMesh point near %.0f%% lies %.0f cm out, not %.0f", deg, fractions[i] * 100.0, flat, reach);
            return PlanState::Searching;
        }
        if (!DR::RouteInLegs(player, from, goals[i], kReachCm)) {
            Info("bearing %d deg: no route reaches the point at %.0f%%", deg, fractions[i] * 100.0);
            return PlanState::Searching;
        }
        from = goals[i];
    }
    plan.in = goals[0];
    plan.out = goals[1];
    Info("bearing %d deg: the point inside the range and the one beyond it are both reached by a route", deg);
    return PlanState::Ready;
}

void PlanReset() { g_nextBearing = 0; }

void WalkStart(const ue_wrap::FVector& to, float reachCm) {
    g_walk = DR::StartBackgroundWalk(to, reachCm, kWalkDeadlineS);
    Info("walking to (%.0f, %.0f, %.0f)", to.X, to.Y, to.Z);
}

int WalkState() { return g_walk ? g_walk->state.load() : 2; }

void WalkReset() {
    if (g_walk) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::voice_engine_drill::detail
