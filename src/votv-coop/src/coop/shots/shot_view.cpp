#include "shot_view.h"

#include "coop/player/players_registry.h"
#include "ue_wrap/devices/fun_gun.h"

#include <algorithm>
#include <cmath>

namespace coop::shots {
using ue_wrap::FRotator;
using ue_wrap::FVector;

FRotator FacingOf(const FVector& dir) {
    constexpr float kRadToDeg = 57.2957795f;
    return {std::asin(std::clamp(dir.Z, -1.f, 1.f)) * kRadToDeg, std::atan2(dir.Y, dir.X) * kRadToDeg, 0.f};
}

namespace {

// The unit forward of a rotation in degrees: (cos pitch cos yaw, cos pitch sin yaw, sin pitch).
FVector ForwardOf(const FRotator& rot) {
    constexpr float kDegToRad = 3.14159265358979f / 180.0f;
    const float p = rot.Pitch * kDegToRad;
    const float y = rot.Yaw * kDegToRad;
    return FVector{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
}

// A place and a rotation become the shot's origin and aim; false when any part is not a number.
bool TakeView(const FVector& loc, const FRotator& rot, FVector& origin, FVector& dir) {
    const FVector fwd = ForwardOf(rot);
    if (!std::isfinite(loc.X) || !std::isfinite(loc.Y) || !std::isfinite(loc.Z) || !std::isfinite(fwd.X) ||
        !std::isfinite(fwd.Y) || !std::isfinite(fwd.Z))
        return false;
    origin = loc;
    dir    = fwd;
    return true;
}

}  // namespace

// Where the gun aims, as the gun itself reads it: its own getView, a pure Blueprint function that returns the camera of
// the player holding it (the camera manager's transform). When that does not answer, the local character's eye view
// point, and then the gun's muzzle; a shot of a body that reads none of the three has no origin to report.
bool ReadView(void* gun, FVector& origin, FVector& dir) {
    namespace Gun = ue_wrap::fun_gun;
    FVector  loc{};
    FRotator rot{};
    if (Gun::ReadGunView(gun, loc, rot) && TakeView(loc, rot, origin, dir)) return true;
    void* me = coop::players::Registry::Get().Local();
    if (Gun::ReadEyeView(me, loc, rot) && TakeView(loc, rot, origin, dir)) return true;
    return Gun::ReadMuzzleView(gun, loc, rot) && TakeView(loc, rot, origin, dir);
}

}  // namespace coop::shots
