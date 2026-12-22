// ue_wrap/core/root_frame.h -- a point in an actor's own axes and back. The axes are UE's rotation matrix of the actor's
// FRotator: X forward, Y right, Z up. Engine math only, no coop state.

#pragma once

#include "ue_wrap/core/types.h"

#include <cmath>

namespace ue_wrap::root_frame {

// The three axes (forward, right, up) of `rot`.
inline void Axes(const FRotator& rot, FVector& ax, FVector& ay, FVector& az) {
    constexpr float kRad = 3.14159265358979f / 180.f;
    const float sp = std::sin(rot.Pitch * kRad), cp = std::cos(rot.Pitch * kRad);
    const float sy = std::sin(rot.Yaw * kRad), cy = std::cos(rot.Yaw * kRad);
    const float sr = std::sin(rot.Roll * kRad), cr = std::cos(rot.Roll * kRad);
    ax = {cp * cy, cp * sy, sp};
    ay = {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp};
    az = {-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp};
}

// `p` from the root's place, with the root's rotation undone: the point in the root's axes.
inline FVector InRootFrame(const FVector& p, const FVector& root, const FRotator& rot) {
    FVector ax, ay, az;
    Axes(rot, ax, ay, az);
    const float dx = p.X - root.X, dy = p.Y - root.Y, dz = p.Z - root.Z;
    return {dx * ax.X + dy * ax.Y + dz * ax.Z, dx * ay.X + dy * ay.Y + dz * ay.Z, dx * az.X + dy * az.Y + dz * az.Z};
}

// The inverse: the world point of `local` in the root's axes.
inline FVector FromRootFrame(const FVector& local, const FVector& root, const FRotator& rot) {
    FVector ax, ay, az;
    Axes(rot, ax, ay, az);
    return {root.X + local.X * ax.X + local.Y * ay.X + local.Z * az.X,
            root.Y + local.X * ax.Y + local.Y * ay.Y + local.Z * az.Y,
            root.Z + local.X * ax.Z + local.Y * ay.Z + local.Z * az.Z};
}

// The rotation `r` turned with a root that turns from `from` to `to`: it lies about the new root as it lay about the old.
inline FRotator Turned(const FRotator& r, const FRotator& from, const FRotator& to) {
    const FVector zero{};
    FVector x, y, z;
    Axes(r, x, y, z);
    x = FromRootFrame(InRootFrame(x, zero, from), zero, to);
    y = FromRootFrame(InRootFrame(y, zero, from), zero, to);
    z = FromRootFrame(InRootFrame(z, zero, from), zero, to);
    constexpr float kDeg = 180.f / 3.14159265358979f;
    const float yaw = std::atan2(x.Y, x.X);
    const float sy = std::sin(yaw), cy = std::cos(yaw);
    return {std::atan2(x.Z, std::sqrt(x.X * x.X + x.Y * x.Y)) * kDeg, yaw * kDeg,
            std::atan2(z.Y * cy - z.X * sy, y.Y * cy - y.X * sy) * kDeg};
}

}  // namespace ue_wrap::root_frame
