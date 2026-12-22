// coop/world/alien_prank_sync.cpp -- see coop/world/alien_prank_sync.h.

#include "coop/world/alien_prank_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace coop::alien_prank_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace WI = ue_wrap::world_instances;

constexpr const wchar_t* kHillClass = L"hillRollerSpawner_C";
constexpr const wchar_t* kHillPath  = L"/Game/objects/hillRollerSpawner.hillRollerSpawner_C";
constexpr const wchar_t* kJumpClass = L"alienJump_C";
constexpr const wchar_t* kJumpPath  = L"/Game/objects/alienJump.alienJump_C";

UE_FACT_FN(kRowHillOverlap, "alien_prank_sync", L"hillRollerSpawner_C",
           L"BndEvt__hillRollerSpawner_Box_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowHillSpawn, "alien_prank_sync", L"hillRollerSpawner_C", L"spawn", Declared);
UE_FACT_FN(kRowJumpOverlap, "alien_prank_sync", L"alienJump_C",
           L"BndEvt__hillRollerSpawner_Box_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowJumpSpawn, "alien_prank_sync", L"alienJump_C", L"spawn", Declared);

constexpr int kTagHillOverlap = 0x4150484F;  // 'APHO'
constexpr int kTagHillSpawn   = 0x41504853;  // 'APHS'
constexpr int kTagJumpOverlap = 0x41504A4F;  // 'APJO'
constexpr int kTagJumpSpawn   = 0x41504A53;  // 'APJS'

constexpr int kMaxTracked = 16;
constexpr float kMatchCm = 120.f;
constexpr uint64_t kRetryMs = 20000;

struct PendingEntry {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    bool isJump = false;
    uint64_t untilMs = 0;
    bool valid = false;
};

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
ue_wrap::FRotator g_pendingRot{};
bool g_hasPendingRot = false;
PendingEntry g_pending[kMaxTracked]{};
uint32_t g_sent = 0, g_spawned = 0, g_fired = 0, g_refused = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}
bool IsHost()   { N::Session* s = Running(); return s && s->role() == N::Role::Host; }
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

// HOST: the spawners the engine announced and this lane has not sent yet. The index names a class as it gets its first
// instance, before that instance's own birth is reported.
struct Born { void* obj; int32_t index; bool isJump; };
void* g_cls[2] = {};  // hillRollerSpawner_C, alienJump_C
bool g_listening = false;
std::vector<Born> g_born;

void OnClassAppeared(void*, void* cls, void*) {
    if (R::NameEquals(R::NameOf(cls), kHillClass)) g_cls[0] = cls;
    else if (R::NameEquals(R::NameOf(cls), kJumpClass)) g_cls[1] = cls;
}
void OnClassGone(void*, void* cls) {
    for (void*& c : g_cls)
        if (c == cls) c = nullptr;
}
void OnCreated(void*, void* obj, void* cls, int32_t index) {
    if (!cls || (cls != g_cls[0] && cls != g_cls[1]) || !IsHost()) return;
    g_born.push_back({obj, index, cls == g_cls[1]});
}

bool Near(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= kMatchCm * kMatchCm;
}

bool Finite(const N::EventCuePayload& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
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

void* FindNear(const wchar_t* cls, const ue_wrap::FVector& at) {
    void* found[kMaxTracked];
    const int n = ue_wrap::world_instances::Find(cls, found, kMaxTracked);
    for (int i = 0; i < n; ++i) {
        ue_wrap::FVector pos{};
        if (!found[i] || !R::IsLive(found[i]) || !E::TryGetActorLocation(found[i], pos)) continue;
        if (Near(pos, at)) return found[i];
    }
    return nullptr;
}

bool SpawnOrMatch(bool isJump, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    const wchar_t* clsName = isJump ? kJumpClass : kHillClass;
    const wchar_t* path = isJump ? kJumpPath : kHillPath;
    if (FindNear(clsName, at)) return true;
    void* cls = R::FindObject(clsName, L"BlueprintGeneratedClass");
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(path);
    if (!cls) return false;
    void* actor = E::BeginDeferredSpawn(cls, at, rot, 1);
    if (!actor) return false;
    if (!E::FinishDeferredSpawn(actor, at, rot)) return false;
    ++g_spawned;
    UE_LOGI("alien_prank: client spawned %ls at (%.0f,%.0f,%.0f)", clsName, at.X, at.Y, at.Z);
    return true;
}

void QueuePending(bool isJump, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    for (auto& slot : g_pending) {
        if (slot.valid && slot.isJump == isJump && Near(slot.at, at)) {
            slot.rot = rot;
            slot.untilMs = ::GetTickCount64() + kRetryMs;
            return;
        }
    }
    for (auto& slot : g_pending) {
        if (!slot.valid) {
            slot.at = at;
            slot.rot = rot;
            slot.isJump = isJump;
            slot.untilMs = ::GetTickCount64() + kRetryMs;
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
        SendCue(s, kCueAlienPrankRot, rot.Pitch, rot.Yaw, rot.Roll, -1);
        SendCue(s, b.isJump ? kCueAlienJumpAt : kCueHillRollerAt, at.X, at.Y, at.Z, -1);
        UE_LOGI("alien_prank: host %ls appeared at (%.0f,%.0f,%.0f) -- EventCue sent", b.isJump ? kJumpClass : kHillClass,
                at.X, at.Y, at.Z);
    }
}

void PlayCueSound(bool isJump, const ue_wrap::FVector& at) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    if (!gm || !R::IsLive(gm)) return;
    const wchar_t* soundName = isJump ? L"outsideAlien-07" : L"outsideAlien-02";
    void* snd = R::FindObject(soundName, L"SoundWave");
    if (snd) E::PlaySoundAtLocation(gm, snd, at, nullptr, 1.f, 1.f);
}

sg::Verdict OnClientRefusePre(const sg::Call& c) {
    (void)c;
    if (!IsClient()) return sg::Verdict::Run;
    if (++g_refused <= 2)
        UE_LOGI("alien_prank: client local overlap/spawn refused -- host props ride the prop lane");
    return sg::Verdict::Cancel;
}

void OnOverlapPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host || !s->connected() || !c.object) return;
    if (c.tag != kTagHillOverlap && c.tag != kTagJumpOverlap) return;
    const bool isJump = c.tag == kTagJumpOverlap;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return;
    SendCue(*s, kCueAlienPrankFire, at.X, at.Y, at.Z, -1);
    UE_LOGI("alien_prank: host %ls overlap fired at (%.0f,%.0f,%.0f) -- EventCue sent",
            isJump ? kJumpClass : kHillClass, at.X, at.Y, at.Z);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    const bool ok =
        sg::WatchName(kRowHillOverlap, kTagHillOverlap, &OnClientRefusePre, &OnOverlapPost) &&
        sg::WatchName(kRowHillSpawn, kTagHillSpawn, &OnClientRefusePre, nullptr) &&
        sg::WatchName(kRowJumpOverlap, kTagJumpOverlap, &OnClientRefusePre, &OnOverlapPost) &&
        sg::WatchName(kRowJumpSpawn, kTagJumpSpawn, &OnClientRefusePre, nullptr);
    if (ok) UE_LOGI("alien_prank: watches on hillRollerSpawner_C and alienJump_C registered");
    else    UE_LOGE("alien_prank_sync: one or more watches were refused");
}

void Tick() {
    N::Session* const s = Running();
    if (!s) return;
    const uint64_t now = ::GetTickCount64();
    if (s->role() == N::Role::Host) {
        SendBorn(*s);
    } else if (s->role() == N::Role::Client) {
        for (auto& slot : g_pending) {
            if (!slot.valid) continue;
            if (SpawnOrMatch(slot.isJump, slot.at, slot.rot) || now > slot.untilMs) slot.valid = false;
        }
    }
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId < kCueAlienPrankRot || p.cueId > kCueAlienPrankFire) return false;
    if (!IsClient() || !Finite(p)) return true;
    if (p.cueId == kCueAlienPrankRot) {
        g_pendingRot = ue_wrap::FRotator{p.x, p.y, p.z};
        g_hasPendingRot = true;
        return true;
    }
    const ue_wrap::FVector at{p.x, p.y, p.z};
    if (p.cueId == kCueHillRollerAt || p.cueId == kCueAlienJumpAt) {
        const bool isJump = p.cueId == kCueAlienJumpAt;
        const ue_wrap::FRotator rot = g_hasPendingRot ? g_pendingRot : ue_wrap::FRotator{};
        g_hasPendingRot = false;
        if (!SpawnOrMatch(isJump, at, rot)) QueuePending(isJump, at, rot);
        return true;
    }
    // kCueAlienPrankFire: play sound and remove the client's cutout copy.
    if (void* hill = FindNear(kHillClass, at)) {
        PlayCueSound(false, at);
        E::DestroyActor(hill);
        ++g_fired;
        UE_LOGI("alien_prank: client played hillRoller fire cue at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
    } else if (void* jump = FindNear(kJumpClass, at)) {
        PlayCueSound(true, at);
        E::DestroyActor(jump);
        ++g_fired;
        UE_LOGI("alien_prank: client played alienJump fire cue at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host) return;
    int sent = 0;
    for (int isJump = 0; isJump <= 1; ++isJump) {
        const wchar_t* clsName = isJump ? kJumpClass : kHillClass;
        void* found[kMaxTracked];
        const int n = ue_wrap::world_instances::Find(clsName, found, kMaxTracked);
        for (int i = 0; i < n; ++i) {
            if (!found[i] || !R::IsLive(found[i])) continue;
            ue_wrap::FVector at{};
            if (!E::TryGetActorLocation(found[i], at)) continue;
            ue_wrap::FRotator rot{};
            E::TryGetActorRotation(found[i], rot);
            SendCue(*s, kCueAlienPrankRot, rot.Pitch, rot.Yaw, rot.Roll, slot);
            SendCue(*s, isJump ? kCueAlienJumpAt : kCueHillRollerAt, at.X, at.Y, at.Z, slot);
            ++sent;
        }
    }
    if (sent > 0) UE_LOGI("alien_prank: sent %d spawner(s) to slot %d", sent, slot);
}

void OnDisconnect() {
    if (g_sent || g_spawned || g_fired || g_refused)
        UE_LOGI("alien_prank: session end -- sent %u, spawned %u, fired %u, refused %u",
                g_sent, g_spawned, g_fired, g_refused);
    g_sent = g_spawned = g_fired = g_refused = 0;
    g_born.clear();
    g_hasPendingRot = false;
    for (auto& slot : g_pending) slot.valid = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::alien_prank_sync
