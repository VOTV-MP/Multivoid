// coop/dev/ragdoll_body_drill_drive.cpp -- the sender's side of the ragdoll drill (see coop/dev/ragdoll_body_drill.h): the local
// player's fall state, the follow arm's verb that moves the local plush, and its rest read. The fall itself is the game's own
// ragdollMode (E::SetMainPlayerRagdollMode) and its end the game's own forceGetUp, called by the arms.

#include "ragdoll_body_drill_detail.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cmath>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace E = ue_wrap::engine;
using ue_wrap::FVector;

constexpr float kAwayCm = 300.f, kPelvisAboveFloorCm = 25.f;

}  // namespace

bool LocalRagdolling() {
    bool ragdoll = false, dead = false;
    return Local() && E::ReadMainPlayerRagdollState(Local(), ragdoll, dead) && ragdoll;
}

bool MovePlushAway() {
    void* const local = Local();
    void* const mesh = local ? E::GetLocalRagdollBodyMesh(local) : nullptr;
    FVector pelvis{};
    ue_wrap::FTransform xf;
    if (!mesh || !E::GetBoneWorldLocationByName(mesh, L"pelvis", pelvis) || !E::ReadComponentWorldTransform(mesh, xf)) return false;
    constexpr int kDirections = 8;
    for (int i = 0; i < kDirections; ++i) {
        const float a = 6.28318531f * static_cast<float>(i) / kDirections;
        const float x = pelvis.X + std::cos(a) * kAwayCm, y = pelvis.Y + std::sin(a) * kAwayCm;
        ue_wrap::trace::Hit hit;
        if (!ue_wrap::trace::LineHitStatDyn(local, {x, y, pelvis.Z + 200.f}, {x, y, pelvis.Z - 600.f}, &hit) || !hit.blocked) continue;
        const FVector want{x, y, hit.point.Z + kPelvisAboveFloorCm};
        if (!E::SetComponentWorldLocation(mesh, FVector{xf.TX + (want.X - pelvis.X), xf.TY + (want.Y - pelvis.Y), xf.TZ + (want.Z - pelvis.Z)}))
            return false;
        // The plush actor owns the pelvis body the velocities are written on.
        if (void* const actor = ue_wrap::reflection::OuterOf(mesh)) E::DriveRagdollBodyPelvisVelocity(actor, FVector{}, FVector{});
        Fact("the local plush's pelvis moved %.0f cm to (%.0f,%.0f,%.0f), velocities zeroed", static_cast<double>(kAwayCm),
             static_cast<double>(want.X), static_cast<double>(want.Y), static_cast<double>(want.Z));
        return true;
    }
    return false;
}

}  // namespace coop::dev::ragdoll_body_drill::detail
