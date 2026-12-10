// coop/dev/director/stuck_watch.cpp -- see coop/dev/director/stuck_watch.h.

#include "coop/dev/director/stuck_watch.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/goal_stand.h"
#include "coop/dev/director/stand_check.h"
#include "coop/session/teleport_client.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace coop::director {
namespace {

constexpr float kHopFirstCm = 300.f;   // a stand nearer than this along the route is not past what holds the walker
constexpr float kHopStepCm  = 200.f;   // route points are tried this far apart
constexpr float kRingMinCm = 120.f;    // the ring about the goal: at least this far from it,
constexpr float kRingMarginCm = 40.f;  // and this much inside the walk's reach
constexpr float kRingBelowCm = 60.f;   // the floor is asked this far under the goal's own height
constexpr int   kTriedShown = 6;       // refused candidates the failure line names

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
                const ue_wrap::FVector& goal, float reachCm, ue_wrap::FVector* out, std::string* tried) {
    int refused = 0;
    auto note = [&](const char* where, const ue_wrap::FVector& at, const char* why) {
        if (++refused > kTriedShown) return;
        char buf[200];
        std::snprintf(buf, sizeof buf, "%s (%.0f,%.0f,%.0f): %s; ", where, at.X, at.Y, at.Z, why);
        *tried += buf;
    };
    // The route from the walker to its end, a point every kHopStepCm from kHopFirstCm on.
    float along = 0.f, next = kHopFirstCm;
    ue_wrap::FVector last = pos;
    for (size_t i = wp; i < waypoints.size(); ++i) {
        const float seg = Flat(last, waypoints[i]);
        for (; seg > 0.f && next <= along + seg; next += kHopStepCm) {
            const float t = (next - along) / seg;
            const ue_wrap::FVector at{last.X + (waypoints[i].X - last.X) * t, last.Y + (waypoints[i].Y - last.Y) * t,
                                      last.Z + (waypoints[i].Z - last.Z) * t};
            const char* why = "";
            if (CheckedStand(walker, at, at.Z, nullptr, out, &why)) return true;
            char where[32];
            std::snprintf(where, sizeof where, "route +%.0f m", next / 100.f);
            note(where, at, why);
        }
        along += seg;
        last = waypoints[i];
    }
    // The goal's own point is no candidate (a solid thing stands there more often than not): its near stand is.
    const char* why = "";
    if (GoalStand(walker, pos, goal, out, &why)) return true;
    *tried += std::string("near the goal: ") + why + "; ";
    // Last, the ring about the goal at its reach less a margin: standing there ends the walk. Its floor is asked at the
    // goal's height less 60 cm, between a goal at the floor (a pile) and one at a hand's height (a button).
    float dx = pos.X - goal.X, dy = pos.Y - goal.Y;
    const float len = std::hypot(dx, dy);
    if (len > 1.f) { dx /= len; dy /= len; } else { dx = 1.f; dy = 0.f; }
    const float ring = (std::max)(kRingMinCm, reachCm - kRingMarginCm);
    if (RingStand(walker, goal, ring, dx, dy, goal.Z - kRingBelowCm, nullptr, out, &why)) return true;
    *tried += std::string("ring about the goal: ") + why;
    if (refused > kTriedShown) *tried += " (" + std::to_string(refused - kTriedShown) + " more route points refused)";
    return false;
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
    if (coop::config::ResolveFlag(coop::config_registry::rows::director_stuck_hop_off)) {
        UE_LOGW("director: STUCK -- the hop is switched off (dev.director_stuck_hop_off): the walker stays");
        return StuckAnswer::Skipped;
    }
    ue_wrap::FVector at{}, now{};
    std::string tried;
    if (!StandAhead(walker, pos, waypoints, wp, goal.targetPos, goal.reachCm, &at, &tried))
        return end("stuck_no_stand", ("no stand to hop to: " + tried).c_str());
    if (!coop::teleport_client::ApplyLocally({at.X, at.Y, at.Z, 0.f, 0.f, 0.f}) ||
        !ue_wrap::engine::TryGetActorLocation(walker, now) || Flat(now, at) > kHopLandedCm)
        return end("stuck_hop_failed", "the game's teleport did not land the walker on the stand");
    UE_LOGI("director: STUCK -- hopped %.0f m along the route to (%.0f,%.0f,%.0f)", Flat(pos, at) / 100.f, at.X, at.Y, at.Z);
    return StuckAnswer::Hopped;
}

}  // namespace coop::director
