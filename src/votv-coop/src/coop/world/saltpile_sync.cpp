// coop/world/saltpile_sync.cpp -- see coop/world/saltpile_sync.h.

#include "coop/world/saltpile_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace coop::saltpile_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace WI = ue_wrap::world_instances;

constexpr const wchar_t* kSaltClass = L"saltpile_C";
constexpr const wchar_t* kSaltPath  = L"/Game/objects/saltpile.saltpile_C";
UE_FACT_FN(kRowDropHeart, "saltpile_sync", L"saltpile_C", L"dropHeart", Declared);
constexpr int kTag = 0x534C5450;  // 'SLTP'

constexpr int kMaxPiles = 64;
constexpr float kMatchCm = 50.f;
constexpr uint64_t kRetryUntilMs = 20000;

struct PendingSpawn {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    bool hideHeart = false;
    uint64_t untilMs = 0;
    bool valid = false;
};

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;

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

// HOST: the piles the engine announced and this lane has not sent yet. The index names a class as it gets its first
// instance, before that instance's own birth is reported.
struct Born { void* obj; int32_t index; };
void* g_cls = nullptr;
bool g_listening = false;
std::vector<Born> g_born;

void OnClassAppeared(void*, void* cls, void*) {
    if (R::NameEquals(R::NameOf(cls), kSaltClass)) g_cls = cls;
}
void OnClassGone(void*, void* cls) {
    if (g_cls == cls) g_cls = nullptr;
}
void OnCreated(void*, void* obj, void* cls, int32_t index) {
    if (cls && cls == g_cls && IsHost()) g_born.push_back({obj, index});
}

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

// HOST: each new one is sent once it can be read; a default object or one already gone is dropped.
void SendBorn(N::Session& s) {
    if (!g_listening)
        g_listening = OI::AddListener({nullptr, &OnCreated, nullptr, &OnClassAppeared, &OnClassGone});
    if (g_born.empty()) return;
    std::vector<Born> born;
    born.swap(g_born);
    for (const Born& b : born) {
        if (!R::IsLiveByIndex(b.obj, b.index)) continue;
        if (R::SlotFlags(b.index) & R::slot_flags::NotYetReadable) {
            g_born.push_back(b);
            continue;
        }
        ue_wrap::FVector at{};
        if (!s.connected() || !WI::IsTakeable(b.obj, b.index, true, ue_wrap::world_identity::CurrentWorld()) ||
            !E::TryGetActorLocation(b.obj, at))
            continue;
        ue_wrap::FRotator rot{};
        E::TryGetActorRotation(b.obj, rot);
        SendPile(s, at, rot, IsHeartHidden(b.obj), -1);
        UE_LOGI("saltpile: host saltpile_C appeared at (%.0f,%.0f,%.0f) -- EventCue sent", at.X, at.Y, at.Z);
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
        SendBorn(*s);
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
        E::TryGetActorRotation(pile, rot);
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
    g_born.clear();
    g_hasPendingRot = false;
    for (auto& slot : g_pending) slot.valid = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::saltpile_sync
