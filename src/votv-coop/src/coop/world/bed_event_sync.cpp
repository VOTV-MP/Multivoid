// coop/world/bed_event_sync.cpp -- see coop/world/bed_event_sync.h.

#include "coop/world/bed_event_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::bed_event_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

constexpr const wchar_t* kBedEventClass = L"bedEvent_C";
constexpr const wchar_t* kBedEventPath  = L"/Game/objects/bedEvent.bedEvent_C";
UE_FACT_FN(kRowRunTrigger, "bed_event_sync", L"trigger_bedEvent_C", L"runTrigger", Declared);
UE_FACT_FN(kRowWoken, "bed_event_sync", L"bedEvent_C", L"woken", Declared);
constexpr int kTagRun   = 0x42454452;  // 'BEDR'
constexpr int kTagWoken = 0x42454457;  // 'BEDW'
constexpr uint64_t kRetryMs = 20000;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
ue_wrap::FVector g_pendingAt{};
bool g_hasPending = false;
uint64_t g_pendingUntil = 0;
uint32_t g_sent = 0, g_spawned = 0, g_ended = 0, g_refused = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

void* FindLive(ue_wrap::FVector* outAt = nullptr) {
    void* found[4];
    const int n = ue_wrap::world_instances::Find(kBedEventClass, found, 4);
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

bool SpawnOrMatch(const ue_wrap::FVector& at) {
    if (FindLive()) return true;
    void* cls = R::FindObject(kBedEventClass, L"BlueprintGeneratedClass");
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(kBedEventPath);
    if (!cls) return false;
    void* actor = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}, 1);
    if (!actor) return false;
    if (!E::FinishDeferredSpawn(actor, at, ue_wrap::FRotator{})) return false;
    ++g_spawned;
    UE_LOGI("bed_event: client spawned bedEvent_C at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
    return true;
}

sg::Verdict OnRunPre(const sg::Call& c) {
    if (c.tag != kTagRun || !IsClient()) return sg::Verdict::Run;
    if (++g_refused <= 2)
        UE_LOGI("bed_event: client local trigger_bedEvent_C::runTrigger refused -- host event drives copy");
    return sg::Verdict::Cancel;
}

void OnRunPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTagRun || !s || s->role() != N::Role::Host || !s->connected() || !c.object) return;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return;
    Send(*s, kCueBedEventAt, at, -1);
    UE_LOGI("bed_event: host trigger_bedEvent_C ran at (%.0f,%.0f,%.0f) -- EventCue sent", at.X, at.Y, at.Z);
}

// CLIENT: the copy hears this machine's own player wake; its woken would teleport them. The host's ends the copy.
sg::Verdict OnWokenPre(const sg::Call& c) {
    if (c.tag != kTagWoken || !IsClient()) return sg::Verdict::Run;
    if (++g_refused <= 2) UE_LOGI("bed_event: client bedEvent_C::woken refused -- the host's ends the copy");
    return sg::Verdict::Cancel;
}

void OnWokenPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTagWoken || !s || s->role() != N::Role::Host || !s->connected() || !c.object) return;
    ue_wrap::FVector at{};
    E::TryGetActorLocation(c.object, at);
    Send(*s, kCueBedEventWoken, at, -1);
    UE_LOGI("bed_event: host bedEvent_C woken() -- EventCue sent");
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    if (sg::WatchName(kRowRunTrigger, kTagRun, &OnRunPre, &OnRunPost) &&
        sg::WatchName(kRowWoken, kTagWoken, &OnWokenPre, &OnWokenPost))
        UE_LOGI("bed_event: watches on trigger_bedEvent_C::runTrigger and bedEvent_C::woken registered");
    else
        UE_LOGE("bed_event_sync: one or more watches were refused");
}

void Tick() {
    if (!Running() || !IsClient() || !g_hasPending) return;
    if (SpawnOrMatch(g_pendingAt) || ::GetTickCount64() > g_pendingUntil) g_hasPending = false;
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueBedEventAt && p.cueId != kCueBedEventWoken) return false;
    if (!IsClient() || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    if (p.cueId == kCueBedEventAt) {
        const ue_wrap::FVector at{p.x, p.y, p.z};
        if (!SpawnOrMatch(at)) {
            g_pendingAt = at;
            g_hasPending = true;
            g_pendingUntil = ::GetTickCount64() + kRetryMs;
        }
    } else {
        g_hasPending = false;
        if (void* actor = FindLive()) {
            if (E::DestroyActor(actor)) {
                ++g_ended;
                UE_LOGI("bed_event: client ended bedEvent_C on host woken()");
            }
        }
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host) return;
    ue_wrap::FVector at{};
    if (!FindLive(&at)) return;
    Send(*s, kCueBedEventAt, at, slot);
    UE_LOGI("bed_event: sent live bedEvent_C to slot %d", slot);
}

void OnDisconnect() {
    if (g_sent || g_spawned || g_ended || g_refused)
        UE_LOGI("bed_event: session end -- sent %u, spawned %u, ended %u, refused %u",
                g_sent, g_spawned, g_ended, g_refused);
    g_sent = g_spawned = g_ended = g_refused = 0;
    g_hasPending = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::bed_event_sync
