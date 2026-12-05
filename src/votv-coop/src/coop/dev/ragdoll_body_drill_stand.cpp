// coop/dev/ragdoll_body_drill_stand.cpp -- where the drill's landscape rises happen: a stand on the landscape.
// See coop/dev/ragdoll_body_drill.h. The landing is the shape of cheats/self_teleport's LandNear: the NavMesh point
// nearest the wanted place, then the game's own teleport, never a raw TeleportTo.

#include "ragdoll_body_drill_detail.h"

#include "coop/session/teleport_client.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <cmath>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
using ue_wrap::FVector;

constexpr FVector kNavExtent{150.f, 150.f, 250.f};
constexpr float kRingCm = 200.f;      // the floor is read at the stand and at this distance around it
constexpr float kNavSlackCm = 300.f;  // how far the NavMesh point may sit from the wanted one
constexpr float kMinNormalZ = 0.9f;   // a floor flatter than this is not a stand

// Whether the floor at `floor` and at four points kRingCm around it is the Landscape: a trace down from just above each hits
// an actor of that class, and the stand's own hit is flat.
bool FloorIsLandscape(void* ctx, const FVector& floor) {
    const FVector pts[5] = {floor, {floor.X + kRingCm, floor.Y, floor.Z}, {floor.X - kRingCm, floor.Y, floor.Z},
                            {floor.X, floor.Y + kRingCm, floor.Z}, {floor.X, floor.Y - kRingCm, floor.Z}};
    for (int i = 0; i < 5; ++i) {
        ue_wrap::trace::Hit hit;
        if (!ue_wrap::trace::LineHitStatDyn(ctx, {pts[i].X, pts[i].Y, floor.Z + 100.f}, {pts[i].X, pts[i].Y, floor.Z - 250.f},
                                            &hit) ||
            !hit.blocked || !hit.actor || R::ClassNameOf(hit.actor) != L"Landscape")
            return false;
        if (i == 0 && hit.normal.Z < kMinNormalZ) return false;
    }
    return true;
}

}  // namespace

bool LandOnLandscape(void* local, FVector* at) {
    FVector from{};
    const float half = E::GetActorCharacterHalfHeight(local);
    if (!E::TryGetActorLocation(local, from) || !(half > 0.f)) return false;
    constexpr float kDistances[] = {1800.f, 1500.f, 2000.f};
    constexpr int kDirections = 16;
    constexpr float kTwoPi = 6.28318531f;
    for (const float dist : kDistances) {
        for (int i = 0; i < kDirections; ++i) {
            const float a = kTwoPi * static_cast<float>(i) / kDirections;
            const FVector want{from.X + std::cos(a) * dist, from.Y + std::sin(a) * dist, from.Z - half};
            FVector floor{};
            if (!E::ProjectToNav(local, want, kNavExtent, &floor)) continue;
            if (std::hypot(floor.X - want.X, floor.Y - want.Y) > kNavSlackCm || !FloorIsLandscape(local, floor)) continue;
            ue_wrap::FRotator view{};
            if (void* const ctrl = E::GetController(local)) view = E::GetControlRotation(ctrl);
            coop::teleport_client::ApplyArgs args{};
            args.locX = floor.X;
            args.locY = floor.Y;
            args.locZ = floor.Z + half;
            args.rotPitch = view.Pitch;
            args.rotYaw = view.Yaw;
            args.rotRoll = view.Roll;
            if (!coop::teleport_client::ApplyLocally(args)) {
                UE_LOGW("ragdoll_drill: [stand] the game's teleport to (%.0f, %.0f, %.0f) reported failure", args.locX,
                        args.locY, args.locZ);
                return false;
            }
            *at = FVector{args.locX, args.locY, args.locZ};
            return true;
        }
    }
    return false;
}

}  // namespace coop::dev::ragdoll_body_drill::detail
