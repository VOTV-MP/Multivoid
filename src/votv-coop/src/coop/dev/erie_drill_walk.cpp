// coop/dev/erie_drill_walk.cpp -- the Erie drill's walk arm: does a guest see the host's Erie walk as it does. See
// coop/dev/erie_drill.h.
//
// The host lays a hold, whose begin play mints a living Erie, and leaves it to its own graph: it gets up, then walks
// to places of its choice. Both peers sample their actor each tick and say one WALK line a second: the way it
// covered, its largest step in one tick, its movement component's velocity, the walk blend its animation stands at,
// its controller and the montage it plays. A copy with a controller of its own fails at once. Once the host's has
// covered its way the host halts it, turns its body and then its mesh apart from the body (as its own tick does on a
// turn) and sends the pose and how many montages it played; the client judges when its copy has taken that pose: it
// played no more than the host's (which may dance on its way), covered most of the way, its animation walked, and its
// mesh faces as the host's does.

#include "erie_drill_detail.h"

#include "coop/net/session.h"

#include "ue_wrap/actors/creature_body.h"
#include "ue_wrap/actors/puppet.h"   // ReadCharacterMovement, DisableMovementTick
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"   // GetController

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace coop::dev::erie_drill::detail {

namespace CP = ue_wrap::creature_presenter;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

namespace {

constexpr float kWayCm = 500.f;        // the host's Erie walks this far before the client is asked
constexpr float kCopyWayCm = 250.f;    // the copy trails by the pose stream's delay, never by half the way
constexpr float kWalkBlend = 30.f;     // the blend is the smoothed speed in cm/s; the game's Erie walks at 100
constexpr float kTurnDeg = 90.f;       // the host turns the body this far from its walk, and the mesh this far from the body
constexpr float kTakenCm = 20.f;       // the copy has taken the host's last pose: this near its place
constexpr float kTakenDeg = 3.f;       //   and its body this near the body's turn
constexpr float kMeshDeg = 15.f;       // the copy's mesh faces as the host's does

// What one peer saw of its actor since the first sample.
struct Track {
    bool seen = false, controlled = false;
    ue_wrap::FVector at{};
    float way = 0.f, step = 0.f, speed = 0.f, blend = 0.f;
    void* montage = nullptr;
    float place = 0.f;
    int plays = 0;
    uint64_t saidAt = 0;

    void Sample(void* erie) {
        ue_wrap::FVector now{};
        if (!E::TryGetActorLocation(erie, now)) return;
        if (seen) {
            const float dx = now.X - at.X, dy = now.Y - at.Y;
            const float d = std::sqrt(dx * dx + dy * dy);
            way += d;
            step = (std::max)(step, d);
        }
        seen = true;
        at = now;
        uint8_t mode = 0;
        ue_wrap::FVector v{};   // stays zero when it does not read
        if (ue_wrap::puppet::ReadCharacterMovement(erie, mode, v)) speed = (std::max)(speed, std::sqrt(v.X * v.X + v.Y * v.Y));
        void* const anim = ObjectOf(erie, L"anim");
        const float walk = anim && R::IsLive(anim) ? FloatOf(anim, L"walkAlpha") : -1.f;
        blend = (std::max)(blend, walk);
        CP::PlayingMontage m{};
        void* const mesh = ObjectOf(erie, L"Mesh");
        const bool playing = mesh && CP::ActiveMontage(mesh, m);
        if (playing && (m.montage != montage || m.position < place)) {
            ++plays;
            Fact("WALK plays montage %ls, section %ls, from %.2f s (play %d)", R::ToString(R::NameOf(m.montage)).c_str(),
                 R::ToString(m.section).c_str(), m.position, plays);
        }
        montage = playing ? m.montage : nullptr;
        place = playing ? m.position : 0.f;
        controlled = controlled || E::GetController(erie) != nullptr;
        const uint64_t t = ::GetTickCount64();
        if (t - saidAt < 1000) return;
        saidAt = t;
        Fact("WALK at (%.0f,%.0f,%.0f): way %.0f cm, largest step %.1f, mode %u, velocity %.0f, blend %.0f, controller %s, "
             "montage %s", now.X, now.Y, now.Z, way, step, static_cast<unsigned>(mode), std::sqrt(v.X * v.X + v.Y * v.Y), walk,
             E::GetController(erie) ? "yes" : "none", playing ? "plays" : "none");
    }
};
Track g_track;

enum class St { Start, WaitNamed, Walks, Done };
St g_s = St::Start;
Wait g_wait;
uint32_t g_eid = 0;

void Go(St s) {
    g_s = s;
    g_wait.Start();
}

// HOST: its Erie stopped where it stands, turned, its mesh turned apart from its body, and that pose said.
bool HaltAndSay(coop::net::Session& s, void* erie) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator turn{};
    if (!E::TryGetActorLocation(erie, at) || !E::TryGetActorRotation(erie, turn)) return false;
    E::SetActorTickEnabled(erie, false);
    if (void* const controller = E::GetController(erie)) E::SetActorTickEnabled(controller, false);
    ue_wrap::puppet::DisableMovementTick(erie);
    const float body = std::remainder(turn.Yaw + kTurnDeg, 360.f);
    if (!E::SetActorLocationAndRotation(erie, at, ue_wrap::FRotator{0.f, body, 0.f})) return false;
    ue_wrap::creature_body::DriveMeshYaw(erie, body + kTurnDeg);
    float mesh = 0.f;
    if (!ue_wrap::creature_body::ReadMeshYaw(erie, mesh)) return false;
    Fact("WALK halted at (%.0f,%.0f): body yaw %.0f, mesh yaw %.0f", at.X, at.Y, body, mesh);
    Say(s, kData | Signed(static_cast<int>(std::lround(at.X))));
    Say(s, kData | Signed(static_cast<int>(std::lround(at.Y))));
    Say(s, kData | Signed(static_cast<int>(std::lround(body))));
    Say(s, kData | Signed(static_cast<int>(std::lround(mesh))));
    Say(s, kData | static_cast<uint32_t>(g_track.plays));
    Say(s, kActed);
    return true;
}

// CLIENT: has this copy taken the pose the host halted in? Then the verdict.
void Judge(void* erie) {
    uint32_t x = 0, y = 0, body = 0, mesh = 0, plays = 0;
    if (!DataWord(1, x) || !DataWord(2, y) || !DataWord(3, body) || !DataWord(4, mesh) || !DataWord(5, plays)) return;
    ue_wrap::FVector at{};
    ue_wrap::FRotator turn{};
    float meshYaw = 0.f;
    if (!E::TryGetActorLocation(erie, at) || !E::TryGetActorRotation(erie, turn) ||
        !ue_wrap::creature_body::ReadMeshYaw(erie, meshYaw))
        return;
    const float hostBody = static_cast<float>(Unsigned(body)), hostMesh = static_cast<float>(Unsigned(mesh));
    if (std::hypot(at.X - static_cast<float>(Unsigned(x)), at.Y - static_cast<float>(Unsigned(y))) > kTakenCm ||
        YawOff(turn.Yaw, hostBody) > kTakenDeg) {
        g_wait.Late("the copy never took the pose the host halted in", kBoundMs * 3);
        return;
    }
    Fact("WALK client: way %.0f cm, largest step %.1f, velocity %.0f, blend %.0f, mesh yaw %.0f of the host's %.0f",
         g_track.way, g_track.step, g_track.speed, g_track.blend, meshYaw, hostMesh);
    g_s = St::Done;
    if (g_track.plays > static_cast<int>(plays))
        return Fail("the copy played a montage of its own: %d play(s), the host's %u", g_track.plays, plays);
    if (g_track.way < kCopyWayCm) return Fail("the copy covered %.0f cm of the host's %.0f", g_track.way, kWayCm);
    if (g_track.blend < kWalkBlend)
        return Fail("the copy covered %.0f cm and its animation never walked (blend %.0f)", g_track.way, g_track.blend);
    if (YawOff(meshYaw, hostMesh) > kMeshDeg)
        return Fail("the copy's mesh faces %.0f degrees off the host's", YawOff(meshYaw, hostMesh));
    Pass("the copy covered the way, its animation walked, and its mesh faces as the host's");
}

}  // namespace

void WalkHostTick(coop::net::Session& s) {
    switch (g_s) {
    case St::Start:
        if (!HostMayStart(s)) return;
        if (!LayProp(L"prop_erieHold_C")) return Invalid("the Erie hold did not spawn");
        Go(St::WaitNamed);
        return;
    case St::WaitNamed: {
        const Counted n = CountLiving();
        if (!n.eid) {
            g_wait.Late("nothing with an element id stood where it was laid");
            return;
        }
        g_eid = n.eid;
        Say(s, kData | g_eid);
        Fact("it stands as eid %u, left to its own graph", g_eid);
        Go(St::Walks);
        return;
    }
    case St::Walks: {
        void* const erie = MirrorOf(g_eid, kErieType);
        if (!erie) return Invalid("the host's Erie is gone before it walked");
        g_track.Sample(erie);
        if (g_track.way < kWayCm) {
            g_wait.Late("the host's Erie did not walk its way", kBoundMs * 2);
            return;
        }
        Fact("WALK host: way %.0f cm, largest step %.1f, velocity %.0f, blend %.0f, %d play(s)", g_track.way, g_track.step,
             g_track.speed, g_track.blend, g_track.plays);
        if (!HaltAndSay(s, erie)) return Invalid("the host's Erie could not be halted and read");
        Go(St::Done);
        return;
    }
    case St::Done:
        g_wait.Late("the client never said its verdict", kBoundMs * 4);
        return;
    }
}

void WalkClientTick(coop::net::Session&) {
    switch (g_s) {
    case St::Start:
        if (!ClientMayStart()) return;
        Go(St::WaitNamed);
        return;
    case St::WaitNamed:
        g_eid = NamedEid();
        if (!g_eid || !MirrorOf(g_eid, kErieType)) {
            g_wait.Late("the host's Erie never stood here as a mirror", kBoundMs * 2);
            return;
        }
        Go(St::Walks);
        return;
    case St::Walks: {
        void* const erie = MirrorOf(g_eid, kErieType);
        if (!erie) return Invalid("the mirror is gone before the host's Erie walked");
        g_track.Sample(erie);
        if (g_track.controlled) return Fail("the copy had a controller");
        if (!Heard(kActed)) {
            g_wait.Late("the host never said that its Erie walked", kBoundMs * 3);
            return;
        }
        return Judge(erie);
    }
    case St::Done:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
