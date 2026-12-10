// coop/dev/director/goal_stand.cpp -- see coop/dev/director/goal_stand.h.

#include "coop/dev/director/goal_stand.h"

#include "coop/dev/director/routes.h"
#include "coop/dev/director/stand_check.h"

#include <cmath>
#include <vector>

namespace coop::director {
namespace {

// The route before the goal the stand is asked at, as offsets from the asked distance: the middle of the band first.
constexpr float kBandCm[] = {0.f, -100.f, 100.f, -200.f, 200.f};

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// The point `cm` along `route` from its first point; false when the route is shorter.
bool PointAlong(const std::vector<ue_wrap::FVector>& route, float cm, ue_wrap::FVector* out) {
    float along = 0.f;
    for (size_t i = 1; i < route.size(); ++i) {
        const float seg = Flat(route[i - 1], route[i]);
        if (seg > 0.f && along + seg >= cm) {
            const float t = (cm - along) / seg;
            *out = {route[i - 1].X + (route[i].X - route[i - 1].X) * t, route[i - 1].Y + (route[i].Y - route[i - 1].Y) * t,
                    route[i - 1].Z + (route[i].Z - route[i - 1].Z) * t};
            return true;
        }
        along += seg;
    }
    return false;
}

}  // namespace

bool GoalStand(void* walker, const ue_wrap::FVector& from, const ue_wrap::FVector& goal, ue_wrap::FVector* out,
               const char** why, float backCm) {
    std::vector<ue_wrap::FVector> route;
    if (!RouteFrom(walker, goal, from, &route) || route.size() < 2) {
        *why = "the goal has no NavMesh route toward the walker";
        return false;
    }
    *why = "the goal's route is shorter than the stand's distance";
    for (const float band : kBandCm) {
        ue_wrap::FVector at{};
        if (!PointAlong(route, backCm + band, &at)) continue;
        if (CheckedStand(walker, at, at.Z, nullptr, out, why)) return true;
    }
    return false;
}

}  // namespace coop::director
