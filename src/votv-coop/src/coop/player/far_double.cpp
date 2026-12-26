// coop/player/far_double.cpp -- see coop/player/far_double.h.

#include "coop/player/far_double.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/client_model.h"
#include "coop/player/far_double_watch.h"
#include "coop/player/players_registry.h"
#include "coop/player/skin_effects.h"
#include "coop/player/skin_shown.h"
#include "coop/player/slot_state.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/daynightcycle.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

namespace coop::far_double {
namespace {

namespace N   = coop::net;
namespace SS  = coop::slot_state;
namespace E   = ue_wrap::engine;
namespace T   = ue_wrap::trace;
namespace Pup = ue_wrap::puppet;
namespace RR  = coop::rare_roll;
using ue_wrap::FVector;

constexpr float kDeg = 57.29578f;
constexpr float kNearestCm = 5500.f, kFarthestCm = 9500.f;
constexpr float kFriendAwayCm = 8000.f;     // from the viewer
constexpr float kFriendAsideCm = 6000.f;    // from the double
constexpr float kFriendAsideDeg = 45.f;     // seen from the viewer
constexpr float kPictureDeg = 62.f, kPictureUpDeg = 45.f;   // the widest picture there is, half of it
constexpr float kRadius = 36.f, kHalf = 92.f;
constexpr ULONGLONG kSeekMs = 240000, kPendingMs = 1200000, kReportMs = 480000;

// ---- shared ----

N::Session* g_session = nullptr;
uint32_t g_rng = 0;

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::far_double_drill);
    return mode;
}

float Away(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y, a.Z - b.Z); }
float YawTo(const FVector& from, const FVector& to) { return std::atan2(to.Y - from.Y, to.X - from.X) * kDeg; }
float Turn(float a, float b) {
    const float d = std::fabs(std::fmod(a - b, 360.f));
    return d > 180.f ? 360.f - d : d;
}

// The viewer is awake in the common world, and so is the friend, out of their sight by distance.
bool Fits(int viewer, int friendSlot) {
    FVector a{}, b{};
    return viewer != friendSlot && SS::About(viewer, a) && SS::About(friendSlot, b) && Away(a, b) >= kFriendAwayCm;
}

// ---- the viewer ----

struct Double {
    enum class Stage : uint8_t { None, Seeking, Stands } stage = Stage::None;
    int friendSlot = -1;
    ULONGLONG until = 0, nextTry = 0, lastStep = 0, nextLook = 0;
    ue_wrap::CachedObjRef actor;
    FVector at{};            // its middle
    bool visible = false;
    float offDeg = 180.f;
    Watch watch;
};
Double g_double;
Tally g_tally;

void* Me() { return coop::players::Registry::Get().Local(); }

FVector Over(const FVector& p, float z) { return {p.X, p.Y, p.Z + z}; }

// In the picture, by its widest.
bool InPicture(const FVector& at, float& offDeg) {
    const FVector eye = E::GetCameraLocation();
    const ue_wrap::FRotator look = E::GetCameraRotation();
    const float yaw = Turn(YawTo(eye, at), look.Yaw);
    const float up = std::atan2(at.Z - eye.Z, std::hypot(at.X - eye.X, at.Y - eye.Y)) * kDeg;
    const float pitch = Turn(up, look.Pitch);
    offDeg = std::hypot(yaw, pitch);
    // Looked at from a steep angle a side is no longer one: nothing is held to be out of the picture then.
    return (yaw < kPictureDeg || std::fabs(Turn(look.Pitch, 0.f)) > 50.f) && pitch < kPictureUpDeg + 20.f;
}

bool ClearTo(const FVector& at) { return T::LineBlockedStatDyn(Me(), E::GetCameraLocation(), at) == 0; }

bool Wet(const FVector& at) {
    void* const water = ue_wrap::object_index::ClassByName(L"waterVolume_C");
    constexpr uint8_t kAll[] = {0, 1, 2, 3, 4, 5};
    void* met[64];
    int32_t n = 0;
    if (!water) return false;
    if (!T::SphereOverlapActors(Me(), at, 120.f, kAll, 6, nullptr, 0, met, 64, &n)) return true;
    for (int32_t i = 0; i < n; ++i)
        if (ue_wrap::reflection::IsDescendantOfAny(ue_wrap::reflection::ClassOf(met[i]), &water, 1)) return true;
    return false;
}

// The middle of a body that stands `away` off at `yaw`.
bool Place(const FVector& me, float yaw, float away, FVector& out) {
    const FVector over{me.X + std::cos(yaw / kDeg) * away, me.Y + std::sin(yaw / kDeg) * away, me.Z + 2500.f};
    T::Hit ground;
    if (!T::CapsuleDrop(Me(), over, kRadius, kHalf, 5000.f, nullptr, 0, &ground) || !ground.blocked || ground.startInside) return false;
    out = {over.X, over.Y, over.Z - ground.distance + 2.f};
    // Level all round: no pole, no treetop, no edge.
    for (int i = 0; i < 4; ++i) {
        const float a = static_cast<float>(i) * 1.5708f;
        const FVector side{out.X + 130.f * std::cos(a), out.Y + 130.f * std::sin(a), out.Z};
        T::Hit h;
        if (!T::LineHitStatDyn(Me(), Over(side, 60.f), Over(side, -230.f), &h) || !h.blocked || h.startInside) return false;
        if (std::fabs(h.point.Z - (out.Z - kHalf)) > 75.f) return false;
    }
    return !Wet(out);
}

void Remove() {
    if (void* const body = g_double.actor.Get()) {
        coop::skin_effects::OnBodyDestroyed(body);
        E::DestroyActor(body);
    }
    g_double.actor.Reset();
}

void Report(bool seen) {
    if (seen) ++g_tally.seen;
    else ++g_tally.given;
    N::FarDoubleReportPayload p{};
    p.seen = seen ? 1 : 0;
    if (!g_session) return;
    if (g_session->role() == N::Role::Host) OnReport(p, SS::Mine());
    else g_session->SendReliable(N::ReliableKind::FarDoubleReport, &p, sizeof(p));
}

void End(bool seen) {
    Remove();
    g_double = Double{};
    Report(seen);
}

bool Stand(const FVector& at) {
    void* const body = Pup::SpawnPuppet(at, nullptr, nullptr);
    if (!body) return false;
    g_double.actor.Set(body);
    E::SetActorEnableCollision(body, false);
    void* const stock = Pup::GetComponentSkeletalMeshAsset(Pup::GetNativeBodyMeshComponent(body));
    const std::string& skin = coop::skin_shown::Of(g_double.friendSlot).shown;
    if (!stock || skin.empty() || coop::client_model::CanWear(skin) != coop::client_model::Wearable::Yes ||
        !coop::client_model::ApplySkinToBody(body, skin, stock)) {
        Remove();
        return false;
    }
    E::SetActorLocation(body, at);
    E::SetActorRotation(body, {0.f, YawTo(at, E::GetCameraLocation()), 0.f});
    g_double.at = at;
    return true;
}

void Seek(ULONGLONG now) {
    if (now >= g_double.until) return End(false);
    if (now < g_double.nextTry) return;
    g_double.nextTry = now + 400;
    FVector me{}, other{};
    if (!Fits(SS::Mine(), g_double.friendSlot) || !SS::About(SS::Mine(), me) || !SS::PlaceOf(g_double.friendSlot, other)) return;
    // [dev] far_double_drill=pair_red: it is put in the picture and stays there whatever is looked at.
    const bool red = Mode() == "pair_red";
    for (int i = 0; i < 2; ++i) {
        const float side = 72.f + RR::Unit(g_rng) * 78.f;
        const float yaw = E::GetCameraRotation().Yaw + (red ? 0.f : (RR::Next(g_rng) & 1) ? side : -side);
        const float away = kNearestCm + RR::Unit(g_rng) * (kFarthestCm - kNearestCm);
        FVector at{};
        float off = 0.f;
        if (Turn(yaw, YawTo(me, other)) < kFriendAsideDeg || !Place(me, yaw, away, at)) continue;
        if (Away(at, other) < kFriendAsideCm || (!red && InPicture(at, off))) continue;
        if (!ClearTo(Over(at, 70.f)) || !ClearTo(at)) continue;
        if (!Stand(at)) return End(false);   // no body, or their skin cannot be put on here
        g_double.stage = Double::Stage::Stands;
        g_double.lastStep = now;
        g_double.watch.holdS = 5.f + RR::Unit(g_rng) * 3.f;
        ++g_tally.stood;
        UE_LOGI("far_double: slot %d's stands %.0f m off", g_double.friendSlot, Away(me, at) / 100.f);
        return;
    }
}

void Look(ULONGLONG now) {
    void* const body = g_double.actor.Get();
    FVector me{};
    // The world took it, or the player is somewhere else: nobody is there to see it go.
    if (!body || !SS::About(SS::Mine(), me)) return End(g_double.watch.Seen());
    Pup::DriveHeadLookAtWorld(body, E::GetCameraLocation());
    if (now < g_double.nextLook) return;
    g_double.nextLook = now + 50;
    const float dt = (std::min)(static_cast<float>(now - g_double.lastStep) / 1000.f, 0.25f);
    g_double.lastStep = now;
    g_double.visible = InPicture(g_double.at, g_double.offDeg) &&
                       (ClearTo(Over(g_double.at, 70.f)) || ClearTo(g_double.at) || ClearTo(Over(g_double.at, -55.f)));
    if (Mode() == "pair_red") return;
    const Watch::Verdict v = g_double.watch.Step(dt, g_double.visible, g_double.offDeg);
    if (v == Watch::Verdict::Stays) return;
    UE_LOGI("far_double: it goes after %.1f s, %.1f s of them seen, held %.1f s", g_double.watch.ageS, g_double.watch.seenS,
            g_double.watch.heldS);
    End(v == Watch::Verdict::Goes);
}

// ---- the host ----

struct Choice {
    bool pending = false;
    ULONGLONG until = 0, askedAt = 0;
    int asked = -1;       // the viewer who was told
    int rolls = 0;        // what the clock had lost before it was won
};
Choice g_choice;
RR::Clock g_clock = NewClock();
ULONGLONG g_nextLook = 0;

bool Order(int viewer, int friendSlot) {
    N::FarDoublePayload p{};
    p.friendSlot = static_cast<uint8_t>(friendSlot);
    if (viewer == SS::Mine()) {
        OnOrder(p);
        return true;
    }
    return g_session && g_session->SendReliableToSlot(viewer, N::ReliableKind::FarDouble, &p, sizeof(p));
}

// A viewer and a friend, all who fit alike.
bool Pick(int& viewer, int& friendSlot) {
    int n = 0;
    for (int a = 0; a < N::kMaxPeers; ++a) {
        if (a != SS::Mine() && !g_session->IsSlotWorldReady(a)) continue;
        for (int b = 0; b < N::kMaxPeers; ++b) {
            if ((b != SS::Mine() && !g_session->IsSlotWorldReady(b)) || !Fits(a, b)) continue;
            if (RR::Next(g_rng) % static_cast<uint32_t>(++n) != 0) continue;
            viewer = a;
            friendSlot = b;
        }
    }
    return n > 0;
}

void HostTick(ULONGLONG now) {
    if (now < g_nextLook) return;
    g_nextLook = now + 1000;
    if (Mode() != "off" || !coop::config::ResolveFlag(::coop::config_registry::rows::world_doubles)) return;
    int32_t hour = 0, minute = 0, day = 0;
    if (!ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day)) return;
    int viewer = -1, friendSlot = -1;
    if (!g_choice.pending) {
        if (!HourFits(hour, day) || !Pick(viewer, friendSlot)) return;
        const int lost = g_clock.lost;
        if (!g_clock.Due(static_cast<int64_t>(day) * 1440 + hour * 60 + minute, g_rng)) return;
        g_choice = {true, now + kPendingMs, 0, -1, lost};
    }
    if (g_choice.asked >= 0) {
        const bool here = g_choice.asked == SS::Mine() || g_session->IsSlotWorldReady(g_choice.asked);
        if (here && now - g_choice.askedAt < kReportMs) return;
        g_choice.asked = -1;
    }
    if (now >= g_choice.until || !HourFits(hour, day)) {
        // Nobody saw one: the clock goes on from where it was.
        g_clock.lost = g_choice.rolls;
        g_choice = Choice{};
        return;
    }
    if (Pick(viewer, friendSlot) && Order(viewer, friendSlot)) {
        g_choice.asked = viewer;
        g_choice.askedAt = now;
    }
}

}  // namespace

void Tick(N::Session& session) {
    g_session = &session;
    const ULONGLONG now = ::GetTickCount64();
    if (!g_rng) g_rng = static_cast<uint32_t>(now) * 2246822519u | 1u;
    if (session.role() == N::Role::Host) HostTick(now);
    switch (g_double.stage) {
    case Double::Stage::Seeking: Seek(now); break;
    case Double::Stage::Stands:  Look(now); break;
    default: break;
    }
}

void OnOrder(const N::FarDoublePayload& p) {
    if (p.friendSlot >= N::kMaxPeers || p.friendSlot == SS::Mine() || g_double.stage != Double::Stage::None) return;
    g_double = Double{};
    g_double.stage = Double::Stage::Seeking;
    g_double.friendSlot = p.friendSlot;
    g_double.until = ::GetTickCount64() + kSeekMs;
}

void OnReport(const N::FarDoubleReportPayload& p, int slot) {
    if (slot != g_choice.asked || !g_choice.pending) return;
    g_choice.asked = -1;
    if (p.seen) g_choice = Choice{};
}

void OnDisconnect() {
    Remove();
    g_double = Double{};
    g_choice = Choice{};
    g_clock = NewClock();
    g_session = nullptr;
}

bool DrillPlace(FVector& out) {
    out = g_double.at;
    return g_double.stage == Double::Stage::Stands;
}
Tally DrillTally() { return g_tally; }
bool DrillSend(int viewer, int friendSlot) { return Order(viewer, friendSlot); }

}  // namespace coop::far_double
