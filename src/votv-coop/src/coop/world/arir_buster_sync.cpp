// coop/world/arir_buster_sync.cpp -- see coop/world/arir_buster_sync.h.

#include "coop/world/arir_buster_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::arir_buster_sync {
namespace {

namespace N = coop::net;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr const wchar_t* kWalkerClass = L"fakeRadarWalker_C";
constexpr const wchar_t* kWalkerPath  = L"/Game/objects/misc/fakeRadarWalker.fakeRadarWalker_C";
constexpr uint64_t kPollMs = 500;
constexpr float kMoveMinCm = 25.f;

std::atomic<N::Session*> g_session{nullptr};
uint64_t g_nextPollMs = 0;

// HOST: tracks the active walker (single active radar blip at a time).
bool g_hostHadWalker = false;
ue_wrap::FVector g_lastSentAt{};

// CLIENT: mirror actor.
ue_wrap::CachedObjRef g_mirror;
uint32_t g_sent = 0, g_spawned = 0, g_ended = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

bool Far(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz >= kMoveMinCm * kMoveMinCm;
}

void* FindWalker(ue_wrap::FVector* outAt = nullptr) {
    void* found[4];
    const int n = ue_wrap::world_instances::Find(kWalkerClass, found, 4);
    for (int i = 0; i < n; ++i) {
        if (!found[i] || !R::IsLive(found[i])) continue;
        if (outAt && !E::TryGetActorLocation(found[i], *outAt)) continue;
        return found[i];
    }
    return nullptr;
}

void Send(N::Session& s, uint32_t cueId, const ue_wrap::FVector& at, int slot) {
    N::EventCuePayload p{};
    p.cueId = cueId;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    if (ok) ++g_sent;
}

void ApplyWalkerAt(const ue_wrap::FVector& at) {
    void* mirror = g_mirror.Get();
    if (!mirror || !R::IsLive(mirror)) {
        void* cls = R::FindObject(kWalkerClass, L"BlueprintGeneratedClass");
        if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(kWalkerPath);
        if (!cls) return;
        mirror = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}, 1);
        if (!mirror || !E::FinishDeferredSpawn(mirror, at, ue_wrap::FRotator{})) return;
        // Disable mirror's own autonomous movement tick so host position is authoritative.
        E::SetActorTickEnabled(mirror, false);
        g_mirror.Set(mirror);
        ++g_spawned;
        UE_LOGI("arir_buster: client spawned fakeRadarWalker_C mirror at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
        return;
    }
    E::SetActorLocation(mirror, at);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void Tick() {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host || !s->connected()) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextPollMs) return;
    g_nextPollMs = now + kPollMs;

    ue_wrap::FVector at{};
    if (FindWalker(&at)) {
        if (!g_hostHadWalker || Far(at, g_lastSentAt)) {
            g_hostHadWalker = true;
            g_lastSentAt = at;
            Send(*s, kCueRadarWalkerAt, at, -1);
        }
    } else if (g_hostHadWalker) {
        g_hostHadWalker = false;
        Send(*s, kCueRadarWalkerEnd, ue_wrap::FVector{}, -1);
        UE_LOGI("arir_buster: host fakeRadarWalker_C ended -- EventCue sent");
    }
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueRadarWalkerAt && p.cueId != kCueRadarWalkerEnd) return false;
    if (!IsClient() || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    if (p.cueId == kCueRadarWalkerAt) {
        ApplyWalkerAt({p.x, p.y, p.z});
    } else {
        if (void* mirror = g_mirror.Get(); mirror && R::IsLive(mirror)) {
            E::DestroyActor(mirror);
            ++g_ended;
            UE_LOGI("arir_buster: client destroyed fakeRadarWalker_C mirror");
        }
        g_mirror.Reset();
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host) return;
    ue_wrap::FVector at{};
    if (!FindWalker(&at)) return;
    Send(*s, kCueRadarWalkerAt, at, slot);
    UE_LOGI("arir_buster: sent active fakeRadarWalker_C to slot %d", slot);
}

void OnDisconnect() {
    if (g_sent || g_spawned || g_ended)
        UE_LOGI("arir_buster: session end -- sent %u, spawned %u, ended %u", g_sent, g_spawned, g_ended);
    g_sent = g_spawned = g_ended = 0;
    g_hostHadWalker = false;
    g_nextPollMs = 0;
    g_mirror.Reset();
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::arir_buster_sync
