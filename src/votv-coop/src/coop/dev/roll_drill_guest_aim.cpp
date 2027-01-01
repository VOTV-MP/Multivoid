// coop/dev/roll_drill_guest_aim.cpp -- the roll drill's aims on the guest: the camera turned at a point until the player's own
// look strikes it and the held roll's preview stands still, on the floor, a wall, beside a wall and on a crate; see
// coop/dev/roll_drill.h. On the drill's thread, read on the game thread.

#include "roll_drill_detail.h"

#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>

namespace coop::dev::roll_drill::detail {
namespace {

namespace E = ue_wrap::engine;
using ue_wrap::FVector;

constexpr float kOnPointUU = 30.f;  // the look strikes this near the point aimed at
constexpr float kWallReachCm = 150.f;  // a wall is looked for this far
constexpr float kFromWallCm = 10.f;
constexpr float kLeastAheadCm = 40.f;  // a floor point nearer than this is under the guest
constexpr float kSkirtUU = 10.f;       // the height a wall is met at above the floor
constexpr float kBesideUU  = 20.f;  // the preview is beside a wall within this

std::string NarrowClass(void* actor) {
    const std::wstring cls = ClassOf(actor);
    return cls.empty() ? std::string("no actor") : TU::Text("%ls", cls.c_str());
}

// The camera turned at `point` until the player's own look strikes near it, and, with a roll in the hand, its preview stands
// still there. The answer is the camera's yaw and the preview (or `-`).
std::string AimSettle(const FVector& point, Pose* previewOut = nullptr) {
    Pose last;
    bool haveRoll = false;
    int steady = 0;
    float yaw = 0.f;
    std::string seen;  // the last read that did not settle
    const bool struck = TU::Poll("the look on the point aimed at, the preview still", 30, [&] {
        AimAt(point);
        ue_wrap::hit_result::Hit hit;
        ue_wrap::hit_result::ReadField(LocalPlayer(), L"hitResult", &hit);
        if (!hit.blocking || Dist(hit.location, point) > kOnPointUU) {
            seen = hit.blocking ? "struck " + NarrowClass(hit.actor) + " at " + Vec(hit.location) : std::string("struck nothing");
            steady = 0;
            return false;
        }
        void* const roll = HeldRoll();
        haveRoll = roll != nullptr;
        if (roll) {
            Pose now;
            if (!PreviewOf(roll, IsPosterRoll(ClassOf(roll)), now) || Dist(now.at, hit.location) > kOnPointUU) {
                seen = "struck " + NarrowClass(hit.actor) + " at " + Vec(hit.location) + ", the preview at " + Vec(now.at);
                steady = 0;
                return false;
            }
            if (steady && Dist(now.at, last.at) > 0.5f) steady = 0;
            last = now;
        }
        yaw = E::GetCameraRotation().Yaw;
        return ++steady >= 3;
    });
    if (!struck) return Bad("the look never struck the point aimed at with a still preview, at " + Vec(point) +
                            ", the last look " + (seen.empty() ? std::string("settled, its preview moving") : seen));
    if (previewOut) *previewOut = last;
    return Ok(TU::Text("%.2f ", yaw) + (haveRoll ? PoseText(last) : std::string("-")));
}

// The nearest wall to `baseYaw`'s left hand at the height of the eyes, where a poster's preview is shown.
bool WallAtEyes(float baseYaw, FVector& out) {
    FVector cam{};
    if (!E::ReadMainPlayerCameraLocation(LocalPlayer(), cam)) return false;
    for (int step = 0; step < kRoundSteps; ++step) {
        ue_wrap::trace::Hit hit;
        if (!ue_wrap::trace::LineHitStatDyn(LocalPlayer(), cam, Ahead(cam, RoundFrom(baseYaw + 90.f, step), kWallReachCm), &hit) ||
            !hit.blocked || std::fabs(hit.normal.Z) >= 0.3f || !ClearView(hit.point))
            continue;
        out = hit.point;
        return true;
    }
    return false;
}

// A point of the floor `kFromWallCm` before a wall, seen from the stand, and the direction of that wall.
bool FloorBesideWall(const FVector& feet, float baseYaw, float& yaw, FVector& out) {
    FVector floor{};
    if (!FloorAt(feet, baseYaw, 0.f, floor)) return false;
    const FVector low{feet.X, feet.Y, floor.Z + kSkirtUU};
    for (int step = 0; step < kRoundSteps; ++step) {
        yaw = RoundFrom(baseYaw + 90.f, step);
        ue_wrap::trace::Hit hit;
        if (!ue_wrap::trace::LineHitStatDyn(LocalPlayer(), low, Ahead(low, yaw, kWallReachCm), &hit) || !hit.blocked) continue;
        const float dist = Dist(low, hit.point) - kFromWallCm;
        if (dist >= kLeastAheadCm && FloorAt(feet, yaw, dist, out) && std::fabs(out.Z - floor.Z) < 2.f && ClearView(out)) return true;
    }
    return false;
}

}  // namespace

std::string GuestAim(std::istream& in, const FVector& feet, float baseYaw) {
    std::string mode;
    in >> mode;
    FVector point{};
    float dist = 0.f;
    if (mode == "at") {
        in >> point.X >> point.Y >> point.Z;
        return AimSettle(point);
    }
    in >> dist;
    bool found = false;
    float yaw = 0.f;
    TU::OnGT([&] {
        if (mode == "wall") found = WallAtEyes(baseYaw, point);
        else if (mode == "beside") found = FloorBesideWall(feet, baseYaw, yaw, point);
        else found = ClearFloor(feet, baseYaw, dist, point);
    });
    if (!found) return Bad("nothing to aim at from the stand, by the word '" + mode + "'");
    Pose preview;
    const std::string answer = AimSettle(point, &preview);
    if (mode != "beside" || answer.compare(0, 2, "ok") != 0) return answer;
    bool beside = false;
    TU::OnGT([&] {
        const FVector from{preview.at.X, preview.at.Y, preview.at.Z + kSkirtUU};
        ue_wrap::trace::Hit hit;
        beside = ue_wrap::trace::LineHitStatDyn(LocalPlayer(), from, Ahead(from, yaw, kBesideUU), &hit) && hit.blocked;
    });
    return beside ? answer : Bad("the preview is not within 20 uu of the wall, at " + Vec(preview.at));
}

std::string GuestAimCrate(uint32_t eid, bool edge) {
    FVector origin{}, extent{}, cam{};
    bool read = false;
    if (!TU::Poll("the host's crate here", kStepS, [&] { return PropActor(eid) != nullptr; }))
        return Bad("the host's crate never reached this world");
    Settle();
    TU::OnGT([&] {
        void* const box = PropActor(eid);
        read = box && E::GetActorBounds(box, true, origin, extent) && E::ReadMainPlayerCameraLocation(LocalPlayer(), cam);
    });
    if (!read) return Bad("the crate's bounds or the camera did not read");
    const float len = std::sqrt((origin.X - cam.X) * (origin.X - cam.X) + (origin.Y - cam.Y) * (origin.Y - cam.Y));
    if (len < 1.f) return Bad("the crate is under the camera");
    // The side of the view, and the crate's half width along it.
    const FVector right{-(origin.Y - cam.Y) / len, (origin.X - cam.X) / len, 0.f};
    const float half = std::fabs(right.X) * extent.X + std::fabs(right.Y) * extent.Y;
    const float off = edge ? half - 4.f : 0.f;
    const FVector top{origin.X + right.X * off, origin.Y + right.Y * off, origin.Z + extent.Z};
    Pose preview;
    const std::string answer = AimSettle(top, &preview);
    if (answer.compare(0, 2, "ok") != 0) return answer;
    const float lateral = (preview.at.X - origin.X) * right.X + (preview.at.Y - origin.Y) * right.Y;
    if (std::fabs(preview.at.Z - top.Z) > 10.f || std::fabs(lateral) > half + 2.f)
        return Bad("the preview is not on the crate, at " + Vec(preview.at));
    if (edge && std::fabs(half - lateral) > 10.f)
        return Bad(TU::Text("the preview is %.1f uu from the crate's edge", half - lateral));
    return answer;
}

}  // namespace coop::dev::roll_drill::detail
