// coop/world/dreambase_sync.cpp -- see coop/world/dreambase_sync.h.

#include "coop/world/dreambase_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::dreambase_sync {
namespace {

namespace N = coop::net;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr const wchar_t* kDreamClass = L"dreamer_dreambase_C";
constexpr const wchar_t* kDreamPath  = L"/Game/objects/dreamer_dreambase.dreamer_dreambase_C";
constexpr float kMatchCm = 100.f;
constexpr uint64_t kPollMs = 1000;
constexpr uint64_t kRetryMs = 20000;

std::atomic<N::Session*> g_session{nullptr};
uint64_t g_nextPollMs = 0;
bool g_hostSent = false;
ue_wrap::FVector g_pendingAt{};
bool g_hasPending = false;
uint64_t g_pendingUntil = 0;
uint32_t g_sent = 0, g_spawned = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

bool Near(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= kMatchCm * kMatchCm;
}

void* FindLive(ue_wrap::FVector* outAt = nullptr) {
    void* found[4];
    const int n = ue_wrap::world_instances::Find(kDreamClass, found, 4);
    for (int i = 0; i < n; ++i) {
        if (!found[i] || !R::IsLive(found[i])) continue;
        if (outAt && !E::TryGetActorLocation(found[i], *outAt)) continue;
        return found[i];
    }
    return nullptr;
}

void Send(N::Session& s, const ue_wrap::FVector& at, int slot) {
    N::EventCuePayload p{};
    p.cueId = kCueDreambaseAt;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    if (ok) ++g_sent;
}

bool SpawnOrMatch(const ue_wrap::FVector& at) {
    ue_wrap::FVector cur{};
    if (FindLive(&cur) && Near(cur, at)) return true;
    void* cls = R::FindObject(kDreamClass, L"BlueprintGeneratedClass");
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(kDreamPath);
    if (!cls) return false;
    void* actor = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}, 1);
    if (!actor) return false;
    if (!E::FinishDeferredSpawn(actor, at, ue_wrap::FRotator{})) return false;
    ++g_spawned;
    UE_LOGI("dreambase: client spawned dreamer_dreambase_C at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void Tick() {
    N::Session* const s = Running();
    if (!s) return;
    const uint64_t now = ::GetTickCount64();
    if (s->role() == N::Role::Host) {
        if (g_hostSent || !s->connected() || now < g_nextPollMs) return;
        g_nextPollMs = now + kPollMs;
        ue_wrap::FVector at{};
        if (FindLive(&at)) {
            g_hostSent = true;
            Send(*s, at, -1);
            UE_LOGI("dreambase: host dreamer_dreambase_C at (%.0f,%.0f,%.0f) -- EventCue sent", at.X, at.Y, at.Z);
        }
    } else if (s->role() == N::Role::Client && g_hasPending) {
        if (SpawnOrMatch(g_pendingAt) || now > g_pendingUntil) g_hasPending = false;
    }
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueDreambaseAt) return false;
    if (!IsClient() || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    const ue_wrap::FVector at{p.x, p.y, p.z};
    if (!SpawnOrMatch(at)) {
        g_pendingAt = at;
        g_hasPending = true;
        g_pendingUntil = ::GetTickCount64() + kRetryMs;
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host) return;
    ue_wrap::FVector at{};
    if (!FindLive(&at)) return;
    Send(*s, at, slot);
    UE_LOGI("dreambase: sent dreamer_dreambase_C to slot %d", slot);
}

void OnDisconnect() {
    if (g_sent || g_spawned)
        UE_LOGI("dreambase: session end -- sent %u, spawned %u", g_sent, g_spawned);
    g_sent = g_spawned = 0;
    g_hostSent = g_hasPending = false;
    g_nextPollMs = 0;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::dreambase_sync
