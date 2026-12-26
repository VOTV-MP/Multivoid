// coop/dev/rows_drill_gunthief_places.cpp -- see coop/dev/rows_drill_gunthief.h.

#include "rows_drill_gunthief.h"

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/dev/director/director.h"  // LookAt
#include "coop/player/hand_item.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <cmath>
#include <sstream>
#include <string>

namespace coop::dev::rows_drill::detail::gun_thief_places {
namespace {

namespace ST = coop::dev::drill_stage;
namespace HI = coop::hand_item;
namespace E  = ue_wrap::engine;
using ue_wrap::FVector;

constexpr float kApartCm = 1500.f;     // the gun from each player
constexpr float kHoldCm = 2000.f;      // where the thief is held, from where the gun lay
constexpr float kPictureCm = 250.f;    // the host from the guest while they are looked at
constexpr int   kPictureFrames = 240;  // a pose held for the rig's picture

float Flat(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }
float Yaw(const FVector& from, const FVector& to) { return std::atan2(to.Y - from.Y, to.X - from.X) * 57.29578f; }

// The host beside the guest, looking at them.
bool HostBeside() {
    bool moved = false;
    TU::OnGT([&] {
        FVector guest{}, at{};
        if (!ST::Puppet() || !E::TryGetActorLocation(ST::Puppet(), guest) ||
            !SpotAround(guest, kPictureCm, Yaw(guest, g_at.gun), at))
            return;
        coop::teleport_client::ApplyArgs to{};
        to.locX = at.X;
        to.locY = at.Y;
        to.locZ = at.Z;
        to.rotYaw = Yaw(at, guest);
        moved = coop::teleport_client::ApplyLocally(to);
    });
    const std::string fault = moved ? GroundFault() : std::string("no place beside the guest took the host");
    if (!fault.empty()) {
        TU::Invalid("%s", fault.c_str());
        return false;
    }
    TU::OnGT([] {
        FVector guest{};
        if (E::TryGetActorLocation(ST::Puppet(), guest)) HostLooksAt({guest.X, guest.Y, guest.Z - 20.f});
    });
    return true;
}

// The guest walks to where the gun lay: where the copy hangs from their body against where the gun does on their own
// screen, which their answer says.
bool HeldOnAWalk() {
    Hang copy;
    std::string text;
    const int n = TU::Send(TU::Text("thief walk %.0f %.0f %.0f", g_at.gun.X, g_at.gun.Y, g_at.gun.Z));
    const TU::Answer answer = TU::Await(n, 150, text, [] { return false; }, [&] {
        TU::OnGT([&] {
            void* const held = HI::MirrorActorForSlot(1);
            FVector body{}, at{};
            if (held && ST::Puppet() && E::TryGetActorLocation(ST::Puppet(), body) && E::TryGetActorLocation(held, at))
                copy.Add(body, at);
        });
    });
    if (answer != TU::Answer::Ok) return false;
    float ahead = 0.f, up = 0.f;
    if (copy.reads < 20 || !(std::istringstream(text) >> ahead >> up)) {
        TU::Invalid("the walk was read %d times here, and the guest said: %s", copy.reads, text.c_str());
        return false;
    }
    UE_LOGI("rows: on the walk the copy of the held gun hung %.1f cm ahead of the guest's body and %.1f over it, %d "
            "reads (%.1f to %.1f); on their own screen %.1f and %.1f", copy.Ahead(), copy.Up(), copy.reads, copy.low,
            copy.high, ahead, up);
    if (std::fabs(copy.Ahead() - ahead) <= kHeldSlackCm && std::fabs(copy.Up() - up) <= kHeldSlackCm) return true;
    TU::Fail("on a walk the host's copy of the held gun does not hang where the guest holds it");
    return false;
}

}  // namespace

Layout g_at;

bool Spot(const FVector& from, float cm, float yaw, FVector& out) {
    const float r = yaw * 0.0174533f;
    FVector ground{};
    if (!E::ProjectToNav(Me(), {from.X + cm * std::cos(r), from.Y + cm * std::sin(r), from.Z}, {200.f, 200.f, 2000.f},
                         &ground) ||
        !SkyFault(Me(), {ground.X, ground.Y, ground.Z + 180.f}).empty())
        return false;
    out = {ground.X, ground.Y, ground.Z + 100.f};
    return true;
}

bool SpotAround(const FVector& from, float cm, float yaw, FVector& out) {
    for (const float turn : kTurns)
        if (Spot(from, cm, yaw + turn, out)) return true;
    return false;
}

// Game thread.
bool LayOut(bool alone) {
    ue_wrap::FRotator rot{};
    if (!Me() || !E::TryGetActorLocation(Me(), g_at.host) || !E::TryGetActorRotation(Me(), rot) ||
        !SpotAround(g_at.host, kApartCm, rot.Yaw, g_at.gun))
        return false;
    if (alone) return true;
    for (const float turn : kTurns)
        if (Spot(g_at.gun, kApartCm, Yaw(g_at.host, g_at.gun) + 90.f + turn, g_at.guest) &&
            Flat(g_at.guest, g_at.host) >= 1000.f)
            return true;
    return false;
}

// Two places 20 m from `lay`, apart from each other and out of the players' reach. Game thread.
bool HoldSpots(const FVector& lay, FVector& a, FVector& b) {
    bool haveA = false;
    for (const float turn : kTurns) {
        FVector spot{};
        if (!Spot(lay, kHoldCm, Yaw(g_at.host, lay) + 90.f + turn, spot) || Flat(spot, lay) < 1500.f ||
            Flat(spot, g_at.host) < 600.f || Flat(spot, g_at.guest) < 600.f)
            continue;
        if (!haveA) {
            a = spot;
            haveA = true;
        } else if (Flat(spot, a) >= 600.f) {
            b = spot;
            return true;
        }
    }
    return false;
}

// The host looks at what the thief does: one the game has not drawn for 3 s removes itself after a failed walk. Game
// thread.
void HostLooksAt(const FVector& at) {
    void* const controller = Me() ? E::GetController(Me()) : nullptr;
    if (controller) E::SetControlRotation(controller, coop::director::LookAt(E::GetCameraLocation(), at));
}

// The guest in the pose `pose`, and the host's copy of the gun in their hand where they hold it.
bool HeldRight(const char* pose) {
    if (!TU::Asked(pose, 90)) return false;
    FVector at{};
    bool read = false;
    if (ST::Frames(30))  // the pose stream has carried it
        TU::OnGT([&] {
            void* const copy = HI::MirrorActorForSlot(1);
            read = copy && E::TryGetActorLocation(copy, at);
        });
    if (read) return TU::Asked(TU::Text("thief held %.1f %.1f %.1f", at.X, at.Y, at.Z), 90);
    TU::Invalid("the copy of the guest's gun did not read");
    return false;
}

bool HeldInPoses() {
    if (!HostBeside()) return false;
    for (const char* const pose : {"stand", "crouch"}) {
        if (!HeldRight(pose)) return false;
        UE_LOGI("rows: PICTURE the guest's pose: %hs", pose);
        if (!ST::Frames(kPictureFrames)) return false;
    }
    return TU::Asked("stand", 90) && HeldOnAWalk();
}

}  // namespace coop::dev::rows_drill::detail::gun_thief_places
