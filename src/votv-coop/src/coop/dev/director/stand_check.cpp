// coop/dev/director/stand_check.cpp -- see coop/dev/director/stand_check.h.

#include "coop/dev/director/stand_check.h"

#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <cmath>

namespace coop::director {
namespace {

namespace E = ue_wrap::engine;

// The NavMesh query box, as shelter_spot's: small horizontally so a projection cannot slide to another room, tall
// enough that the pivot's height need not be exact.
constexpr float kNavExtentHorizCm = 40.f;
constexpr float kNavExtentVertCm  = 250.f;
// How far the stand's floor may be from the height asked for. One storey is about 3 m: a point on the floor below or
// above is another level, a step, a slope or a seated pawn's height is not.
constexpr float kSameLevelCm = 120.f;
// Gap kept between two capsules, as shelter_spot's kClearanceCm.
constexpr float kClearanceCm = 25.f;
// The capsule's column: a trace from its top to this far under the floor hits no solid higher than the floor's own
// roughness, or a prop, a door or a vehicle stands where the body would land.
constexpr float kColumnBelowCm = 30.f;
constexpr float kFloorRoughCm  = 30.f;

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// What a body cannot stand in: level geometry, doors and physics props (EObjectTypeQuery 0 WorldStatic, 1 WorldDynamic,
// 3 PhysicsBody; a pawn is not in the set).
bool ColumnClear(void* walker, const ue_wrap::FVector& floor, float halfH, const char** why) {
    constexpr uint8_t kSolid[3] = {0, 1, 3};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitForObjects(walker, {floor.X, floor.Y, floor.Z + 2.f * halfH},
                                           {floor.X, floor.Y, floor.Z - kColumnBelowCm}, kSolid, 3, nullptr, 0, &hit)) {
        *why = "the capsule's column could not be traced";
        return false;
    }
    if (hit.blocked && hit.point.Z > floor.Z + kFloorRoughCm) {
        *why = "something solid stands in the capsule's column";
        return false;
    }
    return true;
}

}  // namespace

bool CheckedStand(void* walker, const ue_wrap::FVector& want, float levelZ, const ue_wrap::FVector* clearOf,
                  ue_wrap::FVector* out, const char** why) {
    const float halfH  = E::GetActorCharacterHalfHeight(walker);
    const float radius = E::GetActorCharacterRadius(walker);
    if (!(halfH > 0.f) || !(radius > 0.f)) { *why = "the walker's capsule could not be read"; return false; }
    ue_wrap::FVector floor{};
    if (!E::ProjectToNav(walker, want, {kNavExtentHorizCm, kNavExtentHorizCm, kNavExtentVertCm}, &floor)) {
        *why = "no NavMesh floor there";
        return false;
    }
    if (std::fabs(floor.Z - levelZ) > kSameLevelCm) { *why = "the NavMesh floor is on another level"; return false; }
    if (clearOf && Flat(floor, *clearOf) < 2.f * radius + kClearanceCm) {
        *why = "the NavMesh floor is inside the player's capsule";
        return false;
    }
    if (!ColumnClear(walker, floor, halfH, why)) return false;
    *out = {floor.X, floor.Y, floor.Z + halfH};   // the capsule's centre stands one half-height over the floor
    return true;
}

bool RingStand(void* walker, const ue_wrap::FVector& centre, float radiusCm, float dx, float dy, float levelZ,
               const ue_wrap::FVector* clearOf, ue_wrap::FVector* out, const char** why) {
    // The bearing, then each way round by 45 degrees, nearest first, the far side last.
    constexpr float kCos[8] = {1.f, 0.70710678f, 0.70710678f, 0.f, 0.f, -0.70710678f, -0.70710678f, -1.f};
    constexpr float kSin[8] = {0.f, 0.70710678f, -0.70710678f, 1.f, -1.f, 0.70710678f, -0.70710678f, 0.f};
    *why = "no NavMesh floor on any side";
    for (int i = 0; i < 8; ++i) {
        const float rx = dx * kCos[i] - dy * kSin[i];
        const float ry = dx * kSin[i] + dy * kCos[i];
        const ue_wrap::FVector at{centre.X + rx * radiusCm, centre.Y + ry * radiusCm, centre.Z};
        if (CheckedStand(walker, at, levelZ, clearOf, out, why)) return true;
    }
    return false;
}

}  // namespace coop::director
