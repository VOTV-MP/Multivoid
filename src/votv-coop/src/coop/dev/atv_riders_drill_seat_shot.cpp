// coop/dev/atv_riders_drill_seat_shot.cpp -- the ATV riders drill's picture of a judged seat. A dev aid, never a part of the
// verdict: the peer's camera is turned at the judged pelvis and one line, `rig: SHOT <label>`, tells the rig's watcher to take
// a picture of this peer's window (the game's own in-process capture is black for 3D gameplay).
//
// A seat is only seen from near it. The observer stands where it joined (the KPP gate, about 780 m from the ATV, measured in
// run c1 p7), so before its picture it is put on foot beside the ATV: a NavMesh point kStandCm to the ATV's side from which a route
// leads to the ATV, reached by the game's own teleport (teleport_client::ApplyLocally, as the cheat tools and the director's
// stage do), never a raw TeleportTo onto a computed offset. It stays there: nothing the observer's later steps read depends
// on where it stands (they read events), and the ATV's drive runs along its own axis, past a stand at its side. A peer that is
// seated has no controller and so no camera to turn: it takes no picture and says so once.
//
// The label is `atv-seat-<role|rejoined>-step<N>-<pass|fail>`, one per call site (the rejoined life names itself).

#include "atv_riders_drill_detail.h"

#include "coop/dev/atv_riders_join_hold.h"
#include "coop/dev/director/director.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <atomic>
#include <cmath>
#include <vector>

namespace coop::dev::atv_riders_drill::detail {
namespace {

namespace E = ue_wrap::engine;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr float kStandCm = 300.f;     // the observer's stand, to the ATV's side
constexpr float kSlipCm = 100.f;      // the NavMesh point may lie this far (horizontally) from the wanted stand
constexpr float kRouteEndCm = 150.f;  // a route to the ATV counts when it ends this near the ATV's own NavMesh point
constexpr float kLandedCm = 40.f;     // the observer has landed when it stands this near its stand
constexpr float kTurnedDeg = 3.f;     // the camera has turned when its view is this near the wanted one
constexpr int kWaitSteps = 50;        // 100 ms each: a picture that cannot be staged is given up, never held

std::atomic<bool> g_staged{false};    // this life's observer already stands at its stand
std::atomic<bool> g_saidNoShot{false};

float Between(const FVector& a, const FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

float AngleDiffDeg(float a, float b) {
    float d = std::fmod(a - b, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return std::fabs(d);
}

void NoShot(const char* why) {
    if (!g_saidNoShot.exchange(true)) UE_LOGI("atv-seat: no picture of the seat is taken on this peer: %s", why);
}

// The stand and the landing, on the game thread: false with `why` set when no stand was found or the teleport did not report.
bool LandBesideAtv(const FVector& aim, FVector& centre, const char*& why) {
    void* const me = AD::Me();
    void* const atv = AD::Atv(g_key);
    FVector root{};
    FRotator rot{};
    if (!me || !atv || !ue_wrap::atv::GetRootTransform(atv, root, rot)) {
        why = "the player, the ATV or its root does not read";
        return false;
    }
    const float half = E::GetActorCharacterHalfHeight(me);
    FVector atvNav{};
    if (!(half > 0.f) || !E::ProjectToNav(me, root, {200.f, 200.f, 300.f}, &atvNav)) {
        why = "the ATV has no NavMesh point beside it";
        return false;
    }
    constexpr float kRad = 3.14159265358979f / 180.f;
    const float cy = std::cos(rot.Yaw * kRad), sy = std::sin(rot.Yaw * kRad);
    // Its sides first (the driver in profile), then its front and its rear.
    const float off[4][2] = {{0.f, kStandCm}, {0.f, -kStandCm}, {kStandCm, 0.f}, {-kStandCm, 0.f}};
    for (const auto& o : off) {
        const FVector want{root.X + o[0] * cy - o[1] * sy, root.Y + o[0] * sy + o[1] * cy, root.Z};
        FVector stand{};
        if (!E::ProjectToNav(me, want, {150.f, 150.f, 250.f}, &stand)) continue;
        if (std::hypot(stand.X - want.X, stand.Y - want.Y) > kSlipCm) continue;
        std::vector<FVector> route;
        if (!E::FindNavPath(me, stand, atvNav, route) || route.empty() || Between(route.back(), atvNav) > kRouteEndCm) continue;
        centre = {stand.X, stand.Y, stand.Z + half};   // the capsule's centre stands one half-height above the floor
        const FRotator face = coop::director::LookAt(centre, aim);
        coop::teleport_client::ApplyArgs args{};
        args.locX = centre.X;
        args.locY = centre.Y;
        args.locZ = centre.Z;
        args.rotPitch = face.Pitch;
        args.rotYaw = face.Yaw;
        args.rotRoll = 0.f;
        if (!coop::teleport_client::ApplyLocally(args)) {
            why = "the game's teleport reported failure";
            return false;
        }
        return true;
    }
    why = "no NavMesh stand with a route to the ATV lies beside it";
    return false;
}

// The observer put on foot beside the ATV, once per life. False (said) when it could not be, or did not land.
bool StageObserver(const FVector& aim) {
    if (g_staged.load()) return true;
    FVector centre{};
    const char* why = nullptr;
    bool sent = false;
    OnGt([&] { sent = LandBesideAtv(aim, centre, why); });
    if (!sent) {
        NoShot(why);
        return false;
    }
    for (int i = 0; i < kWaitSteps; ++i) {
        FVector at{};
        bool read = false;
        OnGt([&] {
            void* const me = AD::Me();
            read = me && E::TryGetActorLocation(me, at);
        });
        if (read && Between(at, centre) <= kLandedCm) {
            UE_LOGI("atv-seat: the observer stands beside the ATV at (%.0f,%.0f,%.0f) for the picture", centre.X, centre.Y, centre.Z);
            g_staged.store(true);
            return true;
        }
        PS::detail::SleepStep();
    }
    NoShot("the observer did not land at its stand");
    return false;
}

}  // namespace

void PictureOfSeat(int step, bool seated, const FVector& aim) {
    if (MyRole() == kObserver && !StageObserver(aim)) return;
    FRotator want{};
    const char* why = nullptr;
    OnGt([&] {
        void* const me = AD::Me();
        void* const ctrl = me ? E::GetController(me) : nullptr;
        const FVector eye = E::GetCameraLocation();
        if (!ctrl) {
            why = "this player has no controller (it is seated)";
        } else if (eye.X == 0.f && eye.Y == 0.f && eye.Z == 0.f) {
            why = "the camera's place does not read";
        } else {
            want = coop::director::LookAt(eye, aim);
            E::SetControlRotation(ctrl, want);
        }
    });
    if (why) {
        NoShot(why);
        return;
    }
    // The view has turned when the camera manager's own rotation is the wanted one: it takes the control rotation at its next update.
    bool turned = false;
    for (int i = 0; i < kWaitSteps && !turned; ++i) {
        FRotator view{};
        OnGt([&] { view = E::GetCameraRotation(); });
        turned = AngleDiffDeg(view.Yaw, want.Yaw) <= kTurnedDeg && AngleDiffDeg(view.Pitch, want.Pitch) <= kTurnedDeg;
        if (!turned) PS::detail::SleepStep();
    }
    if (!turned) {
        NoShot("the camera did not turn at the pelvis");
        return;
    }
    const std::string who = coop::dev::atv_riders_join_hold::RejoinedLife() ? "rejoined" : RoleName(MyRole());
    UE_LOGI("rig: SHOT atv-seat-%s-step%d-%s", who.c_str(), step, seated ? "pass" : "fail");
}

}  // namespace coop::dev::atv_riders_drill::detail
