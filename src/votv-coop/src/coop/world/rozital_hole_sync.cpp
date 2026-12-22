// coop/world/rozital_hole_sync.cpp -- see coop/world/rozital_hole_sync.h.

#include "coop/world/rozital_hole_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/keyed_objects.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::rozital_hole_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

constexpr const wchar_t* kCtrlClass = L"event_bottomHoleController_C";
constexpr const wchar_t* kCtrlPath  = L"/Game/objects/event_bottomHoleController.event_bottomHoleController_C";
UE_FACT_FN(kRowOverlap, "rozital_hole_sync", L"event_bottomHoleController_C",
           L"BndEvt__event_bottomHoleController_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
constexpr int kTag = 0x525A484C;  // 'RZHL'
constexpr float kMatchCm = 200.f;
constexpr uint64_t kPollMs = 500;
constexpr uint64_t kRetryMs = 20000;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
uint64_t g_nextPollMs = 0;
bool g_hostSentAt = false;
bool g_hostFired = false;
ue_wrap::FVector g_pendingAt{};
bool g_hasPendingAt = false;
uint64_t g_pendingUntil = 0;
uint32_t g_sent = 0, g_spawned = 0, g_applied = 0, g_refused = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

bool Near(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= kMatchCm * kMatchCm;
}

bool Finite(const N::EventCuePayload& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

void* FindCtrl(ue_wrap::FVector* outAt = nullptr) {
    void* found[4];
    const int n = ue_wrap::world_instances::Find(kCtrlClass, found, 4);
    for (int i = 0; i < n; ++i) {
        if (!found[i] || !R::IsLive(found[i])) continue;
        if (outAt && !E::TryGetActorLocation(found[i], *outAt)) continue;
        return found[i];
    }
    return nullptr;
}

void* GetObjectFromKey(const wchar_t* key) {
    void* out = ue_wrap::keyed_objects::Resolve(key);
    return out && R::IsLive(out) ? out : nullptr;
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
    ue_wrap::FVector cur{};
    if (FindCtrl(&cur) && Near(cur, at)) return true;
    void* cls = R::FindObject(kCtrlClass, L"BlueprintGeneratedClass");
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(kCtrlPath);
    if (!cls) return false;
    void* actor = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}, 1);
    if (!actor) return false;
    if (!E::FinishDeferredSpawn(actor, at, ue_wrap::FRotator{})) return false;
    ++g_spawned;
    UE_LOGI("rozital_hole: client spawned event_bottomHoleController_C at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
    return true;
}

// Mirror the non-prop side effects of the overlap: destroy holeGrate and set holeFence StaticMesh Movable.
void ApplyHoleOpen() {
    bool didAny = false;
    if (void* grate = GetObjectFromKey(L"holeGrate")) {
        if (E::DestroyActor(grate)) {
            didAny = true;
            UE_LOGI("rozital_hole: client destroyed holeGrate");
        }
    }
    if (void* fence = GetObjectFromKey(L"holeFence")) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(fence), L"StaticMesh");
        if (off >= 0) {
            void* mesh = nullptr;
            std::memcpy(&mesh, static_cast<const uint8_t*>(fence) + off, sizeof(mesh));
            if (mesh && R::IsLive(mesh)) {
                ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(mesh), L"SetMobility"));
                if (f.valid() && f.Set<uint8_t>(L"NewMobility", 2 /* Movable */) && ue_wrap::Call(mesh, f)) {
                    didAny = true;
                    UE_LOGI("rozital_hole: client set holeFence StaticMesh to Movable");
                }
            }
        }
    }
    if (didAny) ++g_applied;
}

sg::Verdict OnOverlapPre(const sg::Call& c) {
    if (c.tag != kTag || !IsClient()) return sg::Verdict::Run;
    if (++g_refused <= 2)
        UE_LOGI("rozital_hole: client local overlap refused -- host beacons/props ride the prop lane");
    return sg::Verdict::Cancel;
}

void OnOverlapPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTag || !s || s->role() != N::Role::Host || !s->connected() || !c.object) return;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return;
    g_hostFired = true;
    Send(*s, kCueRozitalHoleFire, at, -1);
    UE_LOGI("rozital_hole: host overlap fired at (%.0f,%.0f,%.0f) -- EventCue sent", at.X, at.Y, at.Z);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    if (sg::WatchName(kRowOverlap, kTag, &OnOverlapPre, &OnOverlapPost))
        UE_LOGI("rozital_hole: watch on event_bottomHoleController_C overlap registered");
    else
        UE_LOGE("rozital_hole_sync: watch on %ls::%ls was refused", (kRowOverlap).Class(), (kRowOverlap).Name());
}

void Tick() {
    N::Session* const s = Running();
    if (!s) return;
    const uint64_t now = ::GetTickCount64();
    if (s->role() == N::Role::Host) {
        if (g_hostSentAt || !s->connected() || now < g_nextPollMs) return;
        g_nextPollMs = now + kPollMs;
        ue_wrap::FVector at{};
        if (FindCtrl(&at)) {
            g_hostSentAt = true;
            Send(*s, kCueRozitalHoleAt, at, -1);
            UE_LOGI("rozital_hole: host controller appeared at (%.0f,%.0f,%.0f) -- EventCue sent", at.X, at.Y, at.Z);
        }
    } else if (s->role() == N::Role::Client && g_hasPendingAt) {
        if (SpawnOrMatch(g_pendingAt) || now > g_pendingUntil) g_hasPendingAt = false;
    }
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueRozitalHoleAt && p.cueId != kCueRozitalHoleFire) return false;
    if (!IsClient() || !Finite(p)) return true;
    const ue_wrap::FVector at{p.x, p.y, p.z};
    if (p.cueId == kCueRozitalHoleAt) {
        if (!SpawnOrMatch(at)) {
            g_pendingAt = at;
            g_hasPendingAt = true;
            g_pendingUntil = ::GetTickCount64() + kRetryMs;
        }
    } else {
        ApplyHoleOpen();
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host) return;
    ue_wrap::FVector at{};
    if (FindCtrl(&at)) {
        Send(*s, kCueRozitalHoleAt, at, slot);
        if (g_hostFired) Send(*s, kCueRozitalHoleFire, at, slot);
        UE_LOGI("rozital_hole: sent controller state to slot %d (fired=%d)", slot, g_hostFired ? 1 : 0);
    } else if (g_hostFired) {
        Send(*s, kCueRozitalHoleFire, ue_wrap::FVector{}, slot);
    }
}

void OnDisconnect() {
    if (g_sent || g_spawned || g_applied || g_refused)
        UE_LOGI("rozital_hole: session end -- sent %u, spawned %u, applied %u, refused %u",
                g_sent, g_spawned, g_applied, g_refused);
    g_sent = g_spawned = g_applied = g_refused = 0;
    g_hostSentAt = g_hostFired = g_hasPendingAt = false;
    g_nextPollMs = 0;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::rozital_hole_sync
