// coop/world/saltpile_sync.cpp -- see coop/world/saltpile_sync.h.

#include "coop/world/saltpile_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::saltpile_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

constexpr const wchar_t* kSaltClass = L"saltpile_C";
constexpr const wchar_t* kSaltPath  = L"/Game/objects/saltpile.saltpile_C";
UE_FACT_FN(kRowDropHeart, "saltpile_sync", L"saltpile_C", L"dropHeart", Declared);
constexpr int kTag = 0x534C5450;  // 'SLTP'

constexpr int kMaxPiles = 64;
constexpr float kMatchCm = 50.f;
constexpr uint64_t kPollEveryMs = 500;
constexpr uint64_t kRetryUntilMs = 20000;

struct PileEntry {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    bool heartHidden = false;
    bool valid = false;
};

struct PendingSpawn {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    bool hideHeart = false;
    uint64_t untilMs = 0;
    bool valid = false;
};

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
uint64_t g_nextPollMs = 0;

// HOST: piles already announced during this session.
PileEntry g_seen[kMaxPiles]{};
int g_seenCount = 0;

// CLIENT: last received rotation paired with the next kCueSaltPileAt.
ue_wrap::FRotator g_pendingRot{};
bool g_hasPendingRot = false;
PendingSpawn g_pending[kMaxPiles]{};

uint32_t g_sent = 0, g_spawned = 0, g_heartHidden = 0, g_refused = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}
bool IsHost()   { N::Session* s = Running(); return s && s->role() == N::Role::Host; }
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

bool Near(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= kMatchCm * kMatchCm;
}

bool Finite(const N::EventCuePayload& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

void* HeartComponent(void* pile) {
    const int32_t off = pile ? R::FindPropertyOffset(R::ClassOf(pile), L"heart") : -1;
    if (off < 0) return nullptr;
    void* comp = nullptr;
    std::memcpy(&comp, static_cast<const uint8_t*>(pile) + off, sizeof(comp));
    return comp && R::IsLive(comp) ? comp : nullptr;
}

bool IsHeartHidden(void* pile) {
    void* const heart = HeartComponent(pile);
    if (!heart) return false;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(heart), L"bHiddenInGame", off, mask)) return false;
    return (static_cast<const uint8_t*>(heart)[off] & mask) != 0;
}

bool HideHeart(void* pile) {
    void* const heart = HeartComponent(pile);
    if (!heart) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(heart), L"SetHiddenInGame"));
    if (f.valid() && f.Set<bool>(L"NewHidden", true) && f.Set<bool>(L"bPropagateToChildren", false) &&
        ue_wrap::Call(heart, f)) {
        return true;
    }
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(heart), L"bHiddenInGame", off, mask)) return false;
    static_cast<uint8_t*>(heart)[off] |= mask;
    return true;
}

bool TryGetRotation(void* actor, ue_wrap::FRotator& out) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), L"K2_GetActorRotation"));
    if (!f.valid() || !ue_wrap::Call(actor, f)) return false;
    out = f.Get<ue_wrap::FRotator>(L"ReturnValue");
    return true;
}

void SendCue(N::Session& s, uint32_t cueId, float x, float y, float z, int slot) {
    N::EventCuePayload p{};
    p.cueId = cueId;
    p.x = x;
    p.y = y;
    p.z = z;
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    if (ok) ++g_sent;
}

void SendPile(N::Session& s, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot, bool heartHidden, int slot) {
    SendCue(s, kCueSaltPileRot, rot.Pitch, rot.Yaw, rot.Roll, slot);
    SendCue(s, kCueSaltPileAt, at.X, at.Y, at.Z, slot);
    if (heartHidden) SendCue(s, kCueSaltPileDropHeart, at.X, at.Y, at.Z, slot);
}

void* FindPileNear(const ue_wrap::FVector& at) {
    void* found[kMaxPiles];
    const int n = ue_wrap::world_instances::Find(kSaltClass, found, kMaxPiles);
    for (int i = 0; i < n; ++i) {
        ue_wrap::FVector pos{};
        if (!found[i] || !R::IsLive(found[i]) || !E::TryGetActorLocation(found[i], pos)) continue;
        if (Near(pos, at)) return found[i];
    }
    return nullptr;
}

void* ResolveSaltClass() {
    void* cls = R::FindObject(kSaltClass, L"BlueprintGeneratedClass");
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(kSaltPath);
    return cls;
}

bool SpawnOrMatch(const ue_wrap::FVector& at, const ue_wrap::FRotator& rot, bool hideHeart) {
    if (void* existing = FindPileNear(at)) {
        if (hideHeart) HideHeart(existing);
        return true;
    }
    void* const cls = ResolveSaltClass();
    if (!cls) return false;
    void* const actor = E::BeginDeferredSpawn(cls, at, rot, 1);
    if (!actor) return false;
    if (!E::FinishDeferredSpawn(actor, at, rot)) return false;
    if (hideHeart) HideHeart(actor);
    ++g_spawned;
    UE_LOGI("saltpile: client spawned saltpile_C at (%.0f,%.0f,%.0f) rot=(%.0f,%.0f,%.0f)",
            at.X, at.Y, at.Z, rot.Pitch, rot.Yaw, rot.Roll);
    return true;
}

void QueuePending(const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    for (auto& slot : g_pending) {
        if (slot.valid && Near(slot.at, at)) {
            slot.rot = rot;
            slot.untilMs = ::GetTickCount64() + kRetryUntilMs;
            return;
        }
    }
    for (auto& slot : g_pending) {
        if (!slot.valid) {
            slot.at = at;
            slot.rot = rot;
            slot.hideHeart = false;
            slot.untilMs = ::GetTickCount64() + kRetryUntilMs;
            slot.valid = true;
            return;
        }
    }
}

void PollHostPiles(N::Session& s) {
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextPollMs) return;
    g_nextPollMs = now + kPollEveryMs;

    void* found[kMaxPiles];
    const int n = ue_wrap::world_instances::Find(kSaltClass, found, kMaxPiles);
    for (int i = 0; i < n; ++i) {
        void* const pile = found[i];
        if (!pile || !R::IsLive(pile)) continue;
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(pile, at)) continue;

        bool alreadySeen = false;
        for (int j = 0; j < g_seenCount; ++j) {
            if (g_seen[j].valid && Near(g_seen[j].at, at)) {
                alreadySeen = true;
                break;
            }
        }
        if (alreadySeen) continue;

        ue_wrap::FRotator rot{};
        TryGetRotation(pile, rot);
        const bool hidden = IsHeartHidden(pile);
        if (g_seenCount < kMaxPiles) {
            g_seen[g_seenCount++] = PileEntry{at, rot, hidden, true};
        }
        if (s.connected()) {
            SendPile(s, at, rot, hidden, -1);
            UE_LOGI("saltpile: host saltpile_C appeared at (%.0f,%.0f,%.0f) -- EventCue sent", at.X, at.Y, at.Z);
        }
    }
}

void RetryPendingSpawns() {
    const uint64_t now = ::GetTickCount64();
    for (auto& slot : g_pending) {
        if (!slot.valid) continue;
        if (SpawnOrMatch(slot.at, slot.rot, slot.hideHeart) || now > slot.untilMs) {
            slot.valid = false;
        }
    }
}

// CLIENT: refuse local dropHeart so the client never double-spawns goregib_o (prop lane carries host's).
sg::Verdict OnDropHeartPre(const sg::Call& c) {
    if (c.tag != kTag || !IsClient()) return sg::Verdict::Run;
    if (++g_refused <= 2) UE_LOGI("saltpile: client local dropHeart refused -- host prop lane carries heart");
    return sg::Verdict::Cancel;
}

void OnDropHeartPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTag || !s || s->role() != N::Role::Host || !s->connected() || !c.object) return;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return;
    for (int j = 0; j < g_seenCount; ++j) {
        if (g_seen[j].valid && Near(g_seen[j].at, at)) g_seen[j].heartHidden = true;
    }
    SendCue(*s, kCueSaltPileDropHeart, at.X, at.Y, at.Z, -1);
    UE_LOGI("saltpile: host dropHeart at (%.0f,%.0f,%.0f) -- EventCue sent", at.X, at.Y, at.Z);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    if (sg::WatchName(kRowDropHeart, kTag, &OnDropHeartPre, &OnDropHeartPost))
        UE_LOGI("saltpile: watch on saltpile_C::dropHeart registered");
    else
        UE_LOGE("saltpile_sync: watch on %ls::%ls was refused", (kRowDropHeart).Class(), (kRowDropHeart).Name());
}

void Tick() {
    N::Session* const s = Running();
    if (!s) return;
    if (s->role() == N::Role::Host) {
        PollHostPiles(*s);
    } else if (s->role() == N::Role::Client) {
        RetryPendingSpawns();
    }
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueSaltPileRot && p.cueId != kCueSaltPileAt && p.cueId != kCueSaltPileDropHeart) return false;
    if (!IsClient() || !Finite(p)) return true;

    if (p.cueId == kCueSaltPileRot) {
        g_pendingRot = ue_wrap::FRotator{p.x, p.y, p.z};
        g_hasPendingRot = true;
        return true;
    }
    const ue_wrap::FVector at{p.x, p.y, p.z};
    if (p.cueId == kCueSaltPileAt) {
        const ue_wrap::FRotator rot = g_hasPendingRot ? g_pendingRot : ue_wrap::FRotator{};
        g_hasPendingRot = false;
        if (!SpawnOrMatch(at, rot, false)) QueuePending(at, rot);
        return true;
    }
    // kCueSaltPileDropHeart
    if (void* pile = FindPileNear(at)) {
        if (HideHeart(pile)) {
            ++g_heartHidden;
            UE_LOGI("saltpile: client hid heart on saltpile_C at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
        }
    } else {
        for (auto& slot : g_pending) {
            if (slot.valid && Near(slot.at, at)) {
                slot.hideHeart = true;
                break;
            }
        }
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host) return;
    void* found[kMaxPiles];
    const int n = ue_wrap::world_instances::Find(kSaltClass, found, kMaxPiles);
    int sent = 0;
    for (int i = 0; i < n; ++i) {
        void* const pile = found[i];
        if (!pile || !R::IsLive(pile)) continue;
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(pile, at)) continue;
        ue_wrap::FRotator rot{};
        TryGetRotation(pile, rot);
        SendPile(*s, at, rot, IsHeartHidden(pile), slot);
        ++sent;
    }
    if (sent > 0) UE_LOGI("saltpile: sent %d live saltpile_C actor(s) to slot %d", sent, slot);
}

void OnDisconnect() {
    if (g_sent || g_spawned || g_heartHidden || g_refused)
        UE_LOGI("saltpile: session end -- sent %u, spawned %u, hearts hidden %u, dropHeart refused %u",
                g_sent, g_spawned, g_heartHidden, g_refused);
    g_sent = g_spawned = g_heartHidden = g_refused = 0;
    g_seenCount = 0;
    g_hasPendingRot = false;
    g_nextPollMs = 0;
    for (auto& slot : g_pending) slot.valid = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::saltpile_sync
