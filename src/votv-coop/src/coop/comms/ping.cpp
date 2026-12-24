// coop/comms/ping.cpp -- see coop/comms/ping.h.

#include "coop/comms/ping.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/perf_probe.h"
#include "coop/input/key_token.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/level_visit.h"
#include "coop/player/nick_color.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

namespace coop::ping {
namespace {

namespace N = coop::net;
namespace E = ue_wrap::engine;
namespace WI = ue_wrap::world_identity;
using ue_wrap::FVector;

constexpr uint64_t kCooldownMs = 5000;  // a sent ping to the next, on the pinging peer
// The host's pace per player: a little shorter than the sender's own cooldown, so an ask that waited on the wire still passes.
constexpr N::IntentBudget kAskBudget{1.f, 1.f / 4.5f};
constexpr float kNearCm = 1500.f;       // the ripples are full size within this
constexpr float kMinScale = 0.35f;      // and never smaller than this, however far
constexpr float kDegToRad = 0.01745329f;
constexpr const char* kRefusalName[] = {"size", "not host", "slot", "world not ready", "bad point", "rate"};

N::Session* g_session = nullptr;
std::atomic<int> g_keyVk{0};  // ping.key's key code as the row last said, so a press reads no file
bool        g_asked = false;
uint64_t    g_lastSentMs = 0;  // the local cooldown's start; 0: none

coop::roster_ledger::PerSlotState<N::IntentBucket> g_buckets;
N::RefusalTally g_refusals{"ping"};
uint32_t        g_refused[static_cast<int>(Refusal::Count)] = {};

struct Live {
    bool     on = false;
    FVector  at{};
    uint64_t startMs = 0;
};
Live  g_live[coop::players::kMaxPeers];
Marks g_marks;

struct Ended {
    const char* cause = nullptr;
    float       ageSec = 0.f;
};
Ended g_ended[coop::players::kMaxPeers];  // each slot's last mark's end, for the drills

uint64_t Now() { return ::GetTickCount64(); }
float AgeSec(const Live& l, uint64_t now) { return static_cast<float>(now - l.startMs) / 1000.f; }

// A point a peer may send: finite and inside the bounds every position on the wire is held to.
bool PointOk(const float at[3]) {
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(at[i]) || std::fabs(at[i]) > N::kMaxCoord) return false;
    return true;
}

void End(int slot, const char* cause) {
    Live& l = g_live[slot];
    if (!l.on) return;
    g_ended[slot] = Ended{cause, AgeSec(l, Now())};
    UE_LOGI("ping: mark of slot %d ended: %s at %.2f s", slot, cause, g_ended[slot].ageSec);
    l = Live{};
}

void EndAll(const char* cause) {
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) End(slot, cause);
    g_marks.count = 0;
}

void Apply(int slot, const FVector& at) {
    End(slot, "replaced");
    g_live[slot] = Live{true, at, Now()};
    UE_LOGI("ping: slot %d marked (%.0f,%.0f,%.0f)", slot, at.X, at.Y, at.Z);
}

// HOST: a ping taken: to every client, then here.
void HostSend(int slot, const FVector& at) {
    N::PingPayload p{};
    p.slot = static_cast<uint8_t>(slot);
    p.at[0] = at.X;
    p.at[1] = at.Y;
    p.at[2] = at.Z;
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::ping_broadcast_off);  // [dev] red
    if (!s_off) g_session->SendReliable(N::ReliableKind::Ping, &p, sizeof(p));
    Apply(slot, at);
}

// The view ray's first hit, from the camera along its facing: the world, a prop or a player. The local body, what it holds and
// what it sits on (the ATV it drives, the one it rides behind the driver, a chair) are not in the way.
bool TraceView(FVector& out) {
    auto& reg = coop::players::Registry::Get();
    void* const me = reg.Local();
    if (!me) return false;
    const FVector from = E::GetCameraLocation();
    const ue_wrap::FRotator r = E::GetCameraRotation();
    const float p = r.Pitch * kDegToRad, y = r.Yaw * kDegToRad;
    const FVector dir{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
    const FVector to{from.X + dir.X * N::kMaxCoord, from.Y + dir.Y * N::kMaxCoord, from.Z + dir.Z * N::kMaxCoord};

    void* ignore[5];
    int n = 0;
    ignore[n++] = me;
    if (void* held = coop::hand_carry::LocalHeld()) ignore[n++] = held;
    E::MainPlayerGrabState grab{};
    if (E::ReadMainPlayerGrabState(me, grab) && grab.grabbingActor) ignore[n++] = grab.grabbingActor;
    if (void* seat = coop::atv_sync::ActorSeatedBy(reg.LocalPeerId())) ignore[n++] = seat;
    void* on = nullptr;
    if (E::ReadMainPlayerSittingOn(me, on) && on) ignore[n++] = on;

    const uint8_t types[] = {0, 1, 2, 3};  // WorldStatic, WorldDynamic, Pawn, PhysicsBody
    ue_wrap::trace::Hit hit{};
    if (!ue_wrap::trace::LineHitForObjects(me, from, to, types, 4, ignore, n, &hit) || !hit.blocked) return false;
    // The map's invisible bounds (a ceiling some 800 m up, walls at the edges) are no place: the sky is a miss.
    const std::wstring cls = hit.actor ? ue_wrap::reflection::ClassNameOf(hit.actor) : std::wstring();
    if (cls == L"borders_C") return false;
    out = hit.point;
    UE_LOGI("ping: the view ray hit %ls", cls.c_str());
    return true;
}

void RunAsked() {
    if (!g_session || !g_session->running()) return;
    const bool host = g_session->role() == N::Role::Host;
    if (!host && !g_session->connected()) return;
    const uint64_t now = Now();
    if (g_lastSentMs != 0 && now - g_lastSentMs < kCooldownMs) {
        UE_LOGI("ping: key refused: one ping per 5 s");
        return;
    }
    FVector at{};
    if (!TraceView(at)) {
        UE_LOGI("ping: key refused: the view ray hit nothing");
        return;
    }
    if (host) {
        HostSend(0, at);
    } else {
        N::PingAskPayload p{};
        p.at[0] = at.X;
        p.at[1] = at.Y;
        p.at[2] = at.Z;
        if (!g_session->SendReliable(N::ReliableKind::PingAsk, &p, sizeof(p))) {
            UE_LOGI("ping: key refused: the ask could not be sent");
            return;
        }
    }
    g_lastSentMs = now;
}

// The marks past their life end.
void EndExpired() {
    const uint64_t now = Now();
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        if (g_live[slot].on && AgeSec(g_live[slot], now) >= kLifeSec) End(slot, "expired");
    }
}

// The live marks to the screen, as the nameplates project theirs; a mark past its life is left out.
void Project() {
    g_marks.count = 0;
    const uint64_t now = Now();
    bool any = false;
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        if (g_live[slot].on && AgeSec(g_live[slot], now) < kLifeSec) any = true;
    }
    if (!any) return;
    void* const pc = WI::LocalController();  // not the pawn's: a seated player's body has none
    if (!pc) return;
    const FVector cam = E::GetCameraLocation();
    const ue_wrap::FRotator r = E::GetCameraRotation();
    const float p = r.Pitch * kDegToRad, y = r.Yaw * kDegToRad;
    const float sp = std::sin(p), cp = std::cos(p), sy = std::sin(y), cy = std::cos(y);
    const FVector right{-sy, cy, 0.f};
    const FVector up{-sp * cy, -sp * sy, cp};
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        const Live& l = g_live[slot];
        if (!l.on || AgeSec(l, now) >= kLifeSec) continue;
        // A visited map lies under the main one: a mark across that floor is another place, not shown here.
        if ((cam.Z < coop::level_visit::kVisitFloorZ) != (l.at.Z < coop::level_visit::kVisitFloorZ)) continue;
        Mark& m = g_marks.marks[g_marks.count++];
        m.slot = static_cast<uint8_t>(slot);
        const float dx = l.at.X - cam.X, dy = l.at.Y - cam.Y, dz = l.at.Z - cam.Z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        ue_wrap::FVector2D s{};
        m.inFront = E::ProjectWorldToScreen(pc, l.at, s, false);
        m.x = s.X;
        m.y = s.Y;
        const float sx = dx * right.X + dy * right.Y + dz * right.Z, su = dx * up.X + dy * up.Y + dz * up.Z;
        const float len = std::sqrt(sx * sx + su * su);
        m.dirX = len > 0.001f ? sx / len : 0.f;
        m.dirY = len > 0.001f ? -su / len : 1.f;
        m.scale = dist <= kNearCm ? 1.f : (std::max)(kNearCm / dist, kMinScale);
        m.ageSec = AgeSec(l, now);
        m.distM = dist / 100.f;
        m.colorRGB = coop::nick_color::PackedForSlot(slot);
    }
}

void OnWorldChange() noexcept {
    g_asked = false;
    EndAll("world");
}

void OnKeyRowChanged() {
    const std::string token = coop::config::ResolveString(coop::config_registry::rows::ping_key);
    g_keyVk.store(coop::input::key_token::KeyOfToken(token), std::memory_order_release);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    WI::AddWorldChangeListener(&OnWorldChange);
}

void SubscribeRows() {
    coop::config::Subscribe(coop::config_registry::rows::ping_key, &OnKeyRowChanged);
    OnKeyRowChanged();
}

void Ask() { g_asked = true; }

void Update() {
    coop::dev::perf_probe::Scope perf(coop::dev::perf_probe::Bucket::Ping);
    if (g_refusals.Open()) g_refusals.Flush(N::RefusalTally::Clock::now());
    if (g_asked) {
        g_asked = false;
        RunAsked();
    }
    EndExpired();
    Project();
}

void ProjectMarks() { Project(); }

void NoteRefused(int senderSlot, Refusal why) {
    ++g_refused[static_cast<int>(why)];
    g_refusals.Note(static_cast<uint8_t>(senderSlot), kRefusalName[static_cast<int>(why)], N::RefusalTally::Clock::now());
}

void OnAsk(int senderSlot, const N::PingAskPayload& p) {
    if (!g_session || !g_session->running() || g_session->role() != N::Role::Host) return NoteRefused(senderSlot, Refusal::NotHost);
    if (senderSlot < 1 || senderSlot >= coop::players::kMaxPeers) return NoteRefused(senderSlot, Refusal::Slot);
    if (!g_session->IsSlotWorldReady(senderSlot)) return NoteRefused(senderSlot, Refusal::NotReady);
    static const bool s_unjudged = coop::config::ResolveFlag(coop::config_registry::rows::ping_judge_off);  // [dev] red
    if (!s_unjudged) {
        if (!PointOk(p.at)) return NoteRefused(senderSlot, Refusal::Point);
        if (!g_buckets[senderSlot].Take(kAskBudget, Now())) return NoteRefused(senderSlot, Refusal::Rate);
    }
    HostSend(senderSlot, FVector{p.at[0], p.at[1], p.at[2]});
}

void OnPing(const N::PingPayload& p) {
    if (!g_session || !g_session->connected() || g_session->role() != N::Role::Client) return;
    if (p.slot >= coop::players::kMaxPeers || !PointOk(p.at)) return;
    Apply(p.slot, FVector{p.at[0], p.at[1], p.at[2]});
}

void OnPeerLeft(int slot) {
    // A stopped session's teardown walks every slot: that end is the session's, not a leave.
    if (!g_session || !g_session->running()) return;
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::ping_leave_off);  // [dev] red
    if (!s_off && slot >= 0 && slot < coop::players::kMaxPeers) End(slot, "leave");
}

void OnDisconnect() {
    EndAll("session");
    g_asked = false;
    g_lastSentMs = 0;
    std::memset(g_refused, 0, sizeof(g_refused));
    g_refusals.Clear();
}

const Marks& Current() { return g_marks; }

uint32_t Refused(Refusal why) { return g_refused[static_cast<int>(why)]; }

bool LiveAt(int slot, float out[3]) {
    if (slot < 0 || slot >= coop::players::kMaxPeers || !g_live[slot].on) return false;
    out[0] = g_live[slot].at.X;
    out[1] = g_live[slot].at.Y;
    out[2] = g_live[slot].at.Z;
    return true;
}

int KeyVk() { return g_keyVk.load(std::memory_order_acquire); }

bool LastEnd(int slot, const char*& cause, float& ageSec) {
    if (slot < 0 || slot >= coop::players::kMaxPeers || !g_ended[slot].cause) return false;
    cause = g_ended[slot].cause;
    ageSec = g_ended[slot].ageSec;
    return true;
}

}  // namespace coop::ping
