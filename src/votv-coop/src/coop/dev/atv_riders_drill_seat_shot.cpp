// coop/dev/atv_riders_drill_seat_shot.cpp -- the ATV riders drill's picture of a judged seat. A dev aid, never a part of the
// verdict: the peer's camera is turned at the judged pelvis and one line, `rig: SHOT <label>`, tells the rig's watcher to take
// a picture of this peer's window (the game's own in-process capture is black for 3D gameplay).

// A seat is only seen from near it. The watcher stands where it joined (the KPP gate, about 780 m from the ATV: the log of
// its own teleport and the ATV's place), so before its picture it is put on foot beside the ATV: a NavMesh point on the ATV's
// left or right, at least the ATV's half-width plus kClearCm from the centre of its bounds, with a route to the ATV and a
// clear line of sight from its eye to the pelvis (both sides are tried). The stand itself is the director's checked stand
// (coop/dev/director/stand_check: a NavMesh floor on the ATV's level, clear of the nearest pawn, its column free). The move
// is the game's own teleport (teleport_client::ApplyLocally, as the cheat tools and the director's stage do), never a raw
// TeleportTo onto a computed offset. The ATV's front and rear are never stands: they lie on the axis of
// the drill's drives. The watcher stays at its stand: nothing its later steps read depends on where it stands (they read
// events). A seated peer has no controller and so no camera to turn: it takes no picture and says so. The host sets the
// clock to noon at the drill's start (HostSetsNoon), so the pictures are taken in daylight.

// Only a PASS is pictured: a FAIL ends the run at once (the rig kills the peers on it), so no picture follows one.
// The label is `atv-seat-<role|rejoined>-step<N>-pass`, one per call site (the rejoined life names itself).

#include "atv_riders_drill_detail.h"

#include "coop/dev/atv_riders_join_hold.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/stand_check.h"
#include "coop/dev/set_clock.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

namespace coop::dev::atv_riders_drill::detail {
namespace {

namespace E = ue_wrap::engine;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr float kStandCm = 300.f;      // the least lateral distance of the stand from the ATV's root
constexpr float kClearCm = 150.f;      // the stand lies at least the ATV's half-width plus this from its root
constexpr int kSideSteps = 3;          // the stands tried on a side, each kSideStepCm farther out when the director refuses one
constexpr float kSideStepCm = 100.f;
constexpr float kEyeCm = 160.f;        // the stand's eye above the NavMesh floor, for the sight trace
constexpr float kSlipCm = 50.f;        // margin beyond the least clearance: the director's NavMesh query moves a stand up to 40 cm
constexpr float kRouteEndCm = 150.f;   // a route to the ATV counts when it ends this near the ATV's own NavMesh point
constexpr float kLandedCm = 40.f;      // the watcher has landed when it stands this near its stand
constexpr float kTurnedDeg = 3.f;      // the camera has turned when its view is this near the wanted one
constexpr int kWaitSteps = 50;         // 100 ms each: a picture that cannot be staged is given up, never held

std::atomic<bool> g_staged{false};     // this life's watcher already stands at its stand
std::set<std::string> g_said;          // the reasons already said (the drill's own thread only)

float Between(const FVector& a, const FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

float AngleDiffDeg(float a, float b) {
    float d = std::fmod(a - b, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return std::fabs(d);
}

// Each distinct reason is said once.
void NoShot(const char* why) {
    if (g_said.insert(why).second) UE_LOGI("atv-seat: no picture of the seat is taken on this peer: %s", why);
}

// The centre of the pawn nearest `at` (flat): a remote player's body or the drill's kerfur (null: none), the one the director's
// checked stand is asked to stand clear of. False when no pawn reads. Game thread.
bool NearestBody(const FVector& at, void* kerfur, FVector& out) {
    auto& reg = coop::players::Registry::Get();
    float best = 0.f;
    bool found = false;
    const auto consider = [&](void* body) {
        FVector p{};
        if (!body || !E::TryGetActorLocation(body, p)) return;
        const float d = std::hypot(p.X - at.X, p.Y - at.Y);
        if (!found || d < best) {
            best = d;
            out = p;
            found = true;
        }
    };
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer* const puppet = reg.Puppet(static_cast<uint8_t>(slot));
        consider(puppet && puppet->valid() ? puppet->GetActor() : nullptr);
    }
    consider(kerfur);
    return found;
}

// Why the camera at `eye` does not see `aim`: the class of the first thing a line trace between them meets (static and dynamic
// level geometry and props, and physics bodies; the ATV, the remote players' bodies and the kerfur are ignored, they are what
// is looked at), or the text that the trace did not resolve; empty when the line is clear. Game thread.
std::string SightRefusal(void* me, void* atv, void* kerfur, const FVector& eye, const FVector& aim) {
    std::vector<void*> ignore{atv};
    if (kerfur) ignore.push_back(kerfur);
    auto& reg = coop::players::Registry::Get();
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer* const puppet = reg.Puppet(static_cast<uint8_t>(slot));
        if (void* const body = puppet && puppet->valid() ? puppet->GetActor() : nullptr) ignore.push_back(body);
    }
    constexpr uint8_t kTypes[3] = {0, 1, 3};   // WorldStatic, WorldDynamic, PhysicsBody
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitForObjects(me, eye, aim, kTypes, 3, ignore.data(), static_cast<int32_t>(ignore.size()), &hit))
        return "the sight trace did not resolve";
    if (!hit.blocked) return {};
    const std::wstring cls = hit.actor ? ue_wrap::reflection::ClassNameOf(hit.actor) : L"(no actor)";
    return "sight blocked by " + std::string(cls.begin(), cls.end());   // class names are ASCII
}

// The stand and the landing, on the game thread: false with `why` set when no stand was found or the teleport did not report.
// One log line says the ATV's measurements and why each side was refused.
bool LandBesideAtv(const FVector& aim, uint32_t kerfurEid, FVector& centre, const char*& why) {
    void* const me = AD::Me();
    void* const atv = AD::Atv(g_key);
    FVector root{}, origin{}, extent{};
    FRotator rot{};
    if (!me || !atv || !ue_wrap::atv::GetRootTransform(atv, root, rot)) {
        why = "the player, the ATV or its root does not read";
        return false;
    }
    if (!E::GetActorBounds(atv, false, origin, extent)) {
        why = "the ATV's bounds do not read";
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
    // The ATV's lateral axis is (-sy, cy); its half-width is the world box's reach along it (the box is world-aligned, so this
    // is at least the ATV's own half-width), measured from the box's centre `origin`, which is not the root. The wanted stand
    // lies kSlipCm beyond the least lateral distance, so a NavMesh slip within kSlipCm cannot bring it under it.
    const float halfWidth = std::fabs(sy) * extent.X + std::fabs(cy) * extent.Y;
    const float minLateral = halfWidth + kClearCm;
    const float lateral = minLateral + kSlipCm > kStandCm ? minLateral + kSlipCm : kStandCm;
    void* const kerfur = kerfurEid ? KerfurActorGt(kerfurEid) : nullptr;
    std::string refused[2] = {"not tried", "not tried"};
    int pick = -1;
    // The director's RingStand tries the points round a centre, the ATV's front and rear among them, so the sides are the drill's
    // own candidates: each is proven by the director's CheckedStand (a NavMesh floor on the ATV's level, clear of the nearest pawn,
    // the capsule's column free), then filtered by the ATV's lateral clearance, a route to the ATV and a clear line of sight.
    for (int i = 0; i < 2 && pick < 0; ++i) {
        const float side = i == 0 ? 1.f : -1.f;
        for (int step = 0; step < kSideSteps && pick < 0; ++step) {
            const float reach = lateral + static_cast<float>(step) * kSideStepCm;
            const FVector want{origin.X - side * reach * sy, origin.Y + side * reach * cy, root.Z};
            FVector body{}, stand{};
            const char* why2 = nullptr;
            if (!coop::director::CheckedStand(me, want, atvNav.Z, NearestBody(want, kerfur, body) ? &body : nullptr, &stand, &why2)) {
                refused[i] = why2;
                continue;
            }
            const FVector floor{stand.X, stand.Y, stand.Z - half};
            if (std::fabs(-(stand.X - origin.X) * sy + (stand.Y - origin.Y) * cy) < minLateral) {
                refused[i] = "the NavMesh point lies inside the ATV's clearance";
                continue;
            }
            std::vector<FVector> route;
            if (!E::FindNavPath(me, floor, atvNav, route) || route.empty() || Between(route.back(), atvNav) > kRouteEndCm) {
                refused[i] = "no route from it to the ATV";
                continue;
            }
            // A side is taken only when its camera sees the pelvis through nothing but the ATV and the pawns.
            const std::string blocked = SightRefusal(me, atv, kerfur, {floor.X, floor.Y, floor.Z + kEyeCm}, aim);
            if (!blocked.empty()) {
                refused[i] = blocked;
                continue;
            }
            refused[i] = "taken";
            pick = i;
            centre = stand;
        }
    }
    UE_LOGI("atv-seat: stand: root=(%.0f,%.0f,%.0f) origin=(%.0f,%.0f,%.0f) extent=(%.0f,%.0f,%.0f) "
            "halfWidth=%.0f minLateral=%.0f wanted=%.0f; left: %s; right: %s",
            root.X, root.Y, root.Z, origin.X, origin.Y, origin.Z, extent.X, extent.Y, extent.Z, halfWidth, minLateral, lateral,
            refused[0].c_str(), refused[1].c_str());
    if (pick < 0) {
        why = "no free NavMesh stand with a route to the ATV lies at its left or right";
        return false;
    }
    coop::teleport_client::ApplyArgs args{};
    args.locX = centre.X;
    args.locY = centre.Y;
    args.locZ = centre.Z;
    args.rotPitch = 0.f;   // the stand's yaw only, as every other caller; the camera's pitch comes from the look-at after it
    args.rotYaw = coop::director::LookAt(centre, aim).Yaw;
    args.rotRoll = 0.f;
    if (!coop::teleport_client::ApplyLocally(args)) {
        why = "the game's teleport reported failure";
        return false;
    }
    return true;
}

// The watcher put on foot beside the ATV, once per life. False (said) when it could not be, or did not land.
bool StageWatcher(const FVector& aim) {
    if (g_staged.load()) return true;
    FVector centre{};
    const char* why = nullptr;
    bool sent = false;
    // The drill's kerfur stands beside the ATV: its eid is the rider's once named, else the one the host marked at the fixture.
    uint32_t kerfurEid = g_eid;
    std::string mark;
    if (!kerfurEid && PS::Peek("kerfur-eid", mark)) kerfurEid = static_cast<uint32_t>(std::strtoul(mark.c_str(), nullptr, 10));
    OnGt([&] { sent = LandBesideAtv(aim, kerfurEid, centre, why); });
    if (!sent) {
        NoShot(why);
        return false;
    }
    for (int i = 0; i < kWaitSteps; ++i) {
        if (Aborted()) return false;
        FVector at{};
        bool read = false;
        OnGt([&] {
            void* const me = AD::Me();
            read = me && E::TryGetActorLocation(me, at);
        });
        if (read && Between(at, centre) <= kLandedCm) {
            UE_LOGI("atv-seat: the watcher stands beside the ATV at (%.0f,%.0f,%.0f) for the picture", centre.X, centre.Y,
                    centre.Z);
            g_staged.store(true);
            return true;
        }
        PS::detail::SleepStep();
    }
    NoShot("the watcher did not land at its stand");
    return false;
}

}  // namespace

void PictureOfSeat(int step, const FVector& aim) {
    if (Aborted()) return;
    if (MyRole() == kWatcher && !StageWatcher(aim)) return;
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
    // The view has turned when the camera manager's own rotation is the wanted one: it takes the control rotation at its
    // next update.
    bool turned = false;
    for (int i = 0; i < kWaitSteps && !turned; ++i) {
        if (Aborted()) return;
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
    UE_LOGI("rig: SHOT atv-seat-%s-step%d-pass", who.c_str(), step);
}

void HostSetsNoon() {
    bool set = false;
    for (int i = 0; i < kWaitSteps && !set; ++i) {
        if (Aborted()) return;
        OnGt([&] { set = coop::dev::set_clock::ApplyTimeFraction(0.5f); });
        if (!set) PS::detail::SleepStep();   // the clock is not resolved yet
    }
    if (set)
        UE_LOGI("atv-riders: the host set the clock to noon: the pictures are taken in daylight");
    else
        UE_LOGI("atv-riders: the host could not set the clock to noon: the pictures are taken at the save's hour");
}

}  // namespace coop::dev::atv_riders_drill::detail
