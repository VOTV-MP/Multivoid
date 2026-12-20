// coop/world/arir_ship_sync.cpp -- see coop/world/arir_ship_sync.h.
//
// arirShip_C (0.9.0n): spawned by trigger_eventt_arirShip_C::runTrigger at a random location and
// rotation. Its BeginPlay plays warparrowFly_Skeleton_Montage, scanline cone, flash light,
// shake_wawa_C camera shake, emitter particles and warpOut audio, then destroys itself; it spawns
// no props or NPCs. arirShipAppear_C is a level-placed triggerBase_C whose runTrigger plays its
// appear timeline, point light and eff_arirShipAir particles.

#include "coop/world/arir_ship_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::arir_ship_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

constexpr const wchar_t* kShipClass   = L"arirShip_C";
constexpr const wchar_t* kAppearClass = L"arirShipAppear_C";
UE_FACT_FN(kRowShipBeginPlay, "arir_ship_sync", L"arirShip_C",       L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowAppearRun,     "arir_ship_sync", L"arirShipAppear_C", L"runTrigger",       Declared);
constexpr int kTagShip   = 0x41525348;  // 'ARSH'
constexpr int kTagAppear = 0x41525341;  // 'ARSA'
constexpr int32_t kMaxShips = 8;
constexpr float kNearCm = 500.f;

std::atomic<N::Session*> g_session{nullptr};
bool g_watched = false;
bool g_replayingAppear = false;
ue_wrap::FRotator g_pendingRot{};

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

bool SendCue(N::Session& s, uint32_t id, float x, float y, float z, int slot) {
    N::EventCuePayload p{};
    p.cueId = id;
    p.x = x;
    p.y = y;
    p.z = z;
    return slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                    : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
}

bool SendShip(N::Session& s, void* ship, int slot) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!ship || !E::TryGetActorLocation(ship, at)) return false;
    E::TryGetActorRotation(ship, rot);
    return SendCue(s, kCueArirShipRot, rot.Pitch, rot.Yaw, rot.Roll, slot) &&
           SendCue(s, kCueArirShipSpawn, at.X, at.Y, at.Z, slot);
}

void OnShipBeginPlayPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTagShip || !s || s->role() != N::Role::Host || !s->connected() || !c.object) return;
    const bool sent = SendShip(*s, c.object, -1);
    UE_LOGI("arir_ship: host arirShip_C began play -- EventCue %s", sent ? "sent" : "not sent");
}

sg::Verdict OnAppearRunPre(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTagAppear || !s || s->role() != N::Role::Client || g_replayingAppear) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

void OnAppearRunPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTagAppear || !s || s->role() != N::Role::Host || !s->connected() || !c.object) return;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return;
    const bool sent = SendCue(*s, kCueArirShipAppear, at.X, at.Y, at.Z, -1);
    UE_LOGI("arir_ship: host arirShipAppear_C ran at (%.0f,%.0f,%.0f) -- EventCue %s",
            at.X, at.Y, at.Z, sent ? "sent" : "not sent");
}

void SpawnClientShip(const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    void* existing[kMaxShips];
    const int32_t have = ue_wrap::world_instances::Find(kShipClass, existing, kMaxShips);
    for (int32_t i = 0; i < have; ++i) {
        ue_wrap::FVector e{};
        if (!existing[i] || !R::IsLive(existing[i]) || !E::TryGetActorLocation(existing[i], e)) continue;
        const float dx = e.X - at.X, dy = e.Y - at.Y, dz = e.Z - at.Z;
        if (dx * dx + dy * dy + dz * dz < kNearCm * kNearCm) return;
    }
    void* cls = ue_wrap::object_index::ClassByName(kShipClass);
    if (!cls) cls = R::FindClass(kShipClass);
    void* const copy = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    if (copy) E::FinishDeferredSpawn(copy, at, rot);
    if (!copy || !R::IsLive(copy)) {
        UE_LOGW("arir_ship: failed to spawn client arirShip_C at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
        return;
    }
    UE_LOGI("arir_ship: client spawned arirShip_C at (%.0f,%.0f,%.0f) rot (%.0f,%.0f,%.0f)",
            at.X, at.Y, at.Z, rot.Pitch, rot.Yaw, rot.Roll);
}

void ReplayClientAppear(const ue_wrap::FVector& at) {
    void* found[kMaxShips];
    const int32_t n = ue_wrap::world_instances::Find(kAppearClass, found, kMaxShips);
    void* target = nullptr;
    float bestDist2 = kNearCm * kNearCm;
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::FVector e{};
        if (!found[i] || !R::IsLive(found[i]) || !E::TryGetActorLocation(found[i], e)) continue;
        const float dx = e.X - at.X, dy = e.Y - at.Y, dz = e.Z - at.Z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 <= bestDist2) {
            bestDist2 = d2;
            target = found[i];
        }
    }
    if (!target && n == 1 && found[0] && R::IsLive(found[0])) target = found[0];
    if (!target) {
        UE_LOGW("arir_ship: no client arirShipAppear_C found near (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
        return;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(target), L"runTrigger"));
    if (!f.valid()) return;
    g_replayingAppear = true;
    const bool ran = ue_wrap::Call(target, f);
    g_replayingAppear = false;
    UE_LOGI("arir_ship: client replayed arirShipAppear_C::runTrigger (ran=%d)", ran ? 1 : 0);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched) return;
    g_watched = true;
    const bool s = sg::WatchName(kRowShipBeginPlay, kTagShip, nullptr, &OnShipBeginPlayPost);
    const bool a = sg::WatchName(kRowAppearRun, kTagAppear, &OnAppearRunPre, &OnAppearRunPost);
    if (!s || !a)
        UE_LOGE("arir_ship: a watch was refused (ship=%d appear=%d)", s ? 1 : 0, a ? 1 : 0);
    else
        UE_LOGI("arir_ship: watches on arirShip_C and arirShipAppear_C registered");
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host || slot < 0) return;
    void* ships[kMaxShips];
    const int32_t n = ue_wrap::world_instances::Find(kShipClass, ships, kMaxShips);
    for (int32_t i = 0; i < n; ++i)
        if (ships[i] && R::IsLive(ships[i])) SendShip(*s, ships[i], slot);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueArirShipRot && p.cueId != kCueArirShipSpawn && p.cueId != kCueArirShipAppear) return false;
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Client) return true;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    if (p.cueId == kCueArirShipRot) {
        g_pendingRot = ue_wrap::FRotator{p.x, p.y, p.z};
    } else if (p.cueId == kCueArirShipSpawn) {
        SpawnClientShip(ue_wrap::FVector{p.x, p.y, p.z}, g_pendingRot);
    } else if (p.cueId == kCueArirShipAppear) {
        ReplayClientAppear(ue_wrap::FVector{p.x, p.y, p.z});
    }
    return true;
}

void OnDisconnect() {
    g_pendingRot = ue_wrap::FRotator{};
    g_replayingAppear = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::arir_ship_sync
