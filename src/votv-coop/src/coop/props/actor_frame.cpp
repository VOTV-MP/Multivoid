// coop/props/actor_frame.cpp -- see coop/props/actor_frame.h. The axes are FRotationMatrix's.

#include "coop/props/actor_frame.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <cmath>

namespace coop::actor_frame {
namespace {

namespace E = ue_wrap::engine;
using ue_wrap::FVector;

struct Axes { FVector x, y, z; };
bool PoseOf(void* a, FVector& at, Axes& ax) {
    ue_wrap::FRotator r{};
    if (!a || !E::TryGetActorLocation(a, at) || !E::TryGetActorRotation(a, r)) return false;
    const float d = 3.14159265f / 180.f;
    const float sp = std::sin(r.Pitch * d), cp = std::cos(r.Pitch * d), sy = std::sin(r.Yaw * d), cy = std::cos(r.Yaw * d),
                sr = std::sin(r.Roll * d), cr = std::cos(r.Roll * d);
    ax = {{cp * cy, cp * sy, sp}, {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp},
          {-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp}};
    return true;
}

}  // namespace

bool ToLocal(void* a, const FVector& w, float (&rel)[3]) {
    FVector at{};
    Axes ax{};
    if (!PoseOf(a, at, ax)) return false;
    const FVector d{w.X - at.X, w.Y - at.Y, w.Z - at.Z};
    rel[0] = d.X * ax.x.X + d.Y * ax.x.Y + d.Z * ax.x.Z;
    rel[1] = d.X * ax.y.X + d.Y * ax.y.Y + d.Z * ax.y.Z;
    rel[2] = d.X * ax.z.X + d.Y * ax.z.Y + d.Z * ax.z.Z;
    return true;
}

bool ToWorld(void* a, const float (&rel)[3], FVector& w) {
    FVector at{};
    Axes ax{};
    if (!PoseOf(a, at, ax)) return false;
    w = {at.X + ax.x.X * rel[0] + ax.y.X * rel[1] + ax.z.X * rel[2], at.Y + ax.x.Y * rel[0] + ax.y.Y * rel[1] + ax.z.Y * rel[2],
         at.Z + ax.x.Z * rel[0] + ax.y.Z * rel[1] + ax.z.Z * rel[2]};
    return true;
}

}  // namespace coop::actor_frame
