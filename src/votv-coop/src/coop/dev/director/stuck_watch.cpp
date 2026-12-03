// coop/dev/director/stuck_watch.cpp -- see coop/dev/director/stuck_watch.h.

#include "coop/dev/director/stuck_watch.h"

#include "coop/dev/director/stand_check.h"
#include "coop/session/teleport_client.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>

namespace coop::director {
namespace {

constexpr float kHopMinCm = 500.f;    // a stand nearer than this along the route is not past what holds the walker
constexpr float kHopMaxCm = 2500.f;   // and one further than this is not "further along": the walk resumes from here

constexpr float kHopLandedCm = 150.f;  // the hop landed when the walker reads this near its stand

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

}  // namespace

float RouteLeftCm(const ue_wrap::FVector& pos, const std::vector<ue_wrap::FVector>& waypoints, size_t wp,
                  const ue_wrap::FVector& goal) {
    if (wp >= waypoints.size()) return Flat(pos, goal);
    float cm = Flat(pos, waypoints[wp]);
    for (size_t i = wp + 1; i < waypoints.size(); ++i) cm += Flat(waypoints[i - 1], waypoints[i]);
    return cm + Flat(waypoints.back(), goal);
}

bool StandAhead(void* walker, const ue_wrap::FVector& pos, const std::vector<ue_wrap::FVector>& waypoints, size_t wp,
                const ue_wrap::FVector& goal, ue_wrap::FVector* out, const char** why) {
    *why = "the route has no point ahead";
    float along = 0.f;
    ue_wrap::FVector last = pos;
    for (size_t i = wp; i < waypoints.size() && along <= kHopMaxCm; ++i) {
        along += Flat(last, waypoints[i]);
        last = waypoints[i];
        if (along < kHopMinCm) continue;
        if (CheckedStand(walker, waypoints[i], waypoints[i].Z, nullptr, out, why)) return true;
    }
    // The route ends before it is far enough, or its points are no place to stand: the goal's own stand.
    return CheckedStand(walker, goal, goal.Z, nullptr, out, why);
}

StuckAnswer HopPastStuck(DirectorGoal& goal, void* walker, const ue_wrap::FVector& pos, int leg, int hits, bool carry,
                         float seconds, const std::vector<ue_wrap::FVector>& waypoints, size_t wp) {
    UE_LOGW("director: STUCK %.0f s at (%.0f,%.0f,%.0f) on leg %d for %s", seconds, pos.X, pos.Y, pos.Z, leg,
            goal.why.c_str());
    if (carry) return StuckAnswer::Carry;
    auto end = [&](const char* reason, const char* why) {
        UE_LOGW("director: STUCK -- %s: the walk ends", why);
        goal.failed = true;
        goal.failReason = reason;
        return StuckAnswer::Ended;
    };
    if (hits > 1) return end("stuck", "the walk was stuck again after the hop");
    ue_wrap::FVector at{}, now{};
    const char* why = "";
    if (!StandAhead(walker, pos, waypoints, wp, goal.targetPos, &at, &why)) return end("stuck_no_stand", why);
    if (!coop::teleport_client::ApplyLocally({at.X, at.Y, at.Z, 0.f, 0.f, 0.f}) ||
        !ue_wrap::engine::TryGetActorLocation(walker, now) || Flat(now, at) > kHopLandedCm)
        return end("stuck_hop_failed", "the game's teleport did not land the walker on the stand");
    UE_LOGI("director: STUCK -- hopped %.0f m along the route to (%.0f,%.0f,%.0f)", Flat(pos, at) / 100.f, at.X, at.Y, at.Z);
    return StuckAnswer::Hopped;
}

}  // namespace coop::director
