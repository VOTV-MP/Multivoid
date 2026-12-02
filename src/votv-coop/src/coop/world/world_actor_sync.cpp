// coop/world/world_actor_sync.cpp -- see coop/world/world_actor_sync.h. The host-authoritative
// mirror of the non-character event actors (the saucers, the mothership, the ariral ships, the
// sky UFO, the jellyfish, the firetank): the host PRE and POST observers, the client suppress
// interceptor and the lifecycle in one TU, with the client receiver in world_actor_mirror.cpp;
// the host and client paths share the module-resolved UFunction pointers. Identity is the
// class name, matched with NameEquals against the allowlist, not a resolved UClass set: event
// classes load lazily when their event approaches, so gating the interceptor on resolution
// would never arm it and a per-tick re-resolve would race the spawn, while a class's FName is
// readable the instant it exists. Leaf names, exactly; a subclass that surfaces is curated
// into the allowlist.

#include "coop/world/world_actor_sync.h"
#include "coop/world/ufo_sync.h"

#include "world_actor_detail.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/piramid_sync.h"  // the piramid heading
#include "coop/dev/wa_keep_drill.h"  // [dev] the keep drill: the host edge noted, and its red arm

#include "coop/items/coingun_sync.h"   // the coin birth value
#include "coop/element/element_deleter.h"
#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors/NpcMirrors/WaMirrors
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/element/identity_destroy.h"  // RetireMirror (the single destroy funnel, Inc B)
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>   // memcpy
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::world_actor_sync {
namespace {

namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;

UE_FACT_FN(kRowBeginDeferredSpawn, "world_actor_sync", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass",
           Declared);
UE_FACT_FN(kRowK2DestroyActor, "world_actor_sync", L"Actor", L"K2_DestroyActor", Declared);

std::atomic<coop::net::Session*> g_session{nullptr};
inline coop::net::Session* LoadSession() { return g_session.load(std::memory_order_acquire); }

std::atomic<bool> g_installed{false};
// True if Install permanently disabled the lifecycle (no K2_DestroyActor, or the observer
// table full); the host broadcast gates on it, so a partial install never leaks Elements.
std::atomic<bool> g_disabledThisProcess{false};

// The spawn path, resolved once at Install and shared by the host interceptor and the client
// materialise.
void*   g_spawnFn = nullptr;
int32_t g_spawnActorClassParamOff = -1;
int32_t g_spawnReturnParamOff = -1;
int32_t g_spawnXformParamOff = -1;
void*   g_finishSpawnFn = nullptr;
void*   g_gsCdo = nullptr;
void*   g_k2DestroyFn = nullptr;

// The bypass slot for wire-received spawns on the client: set on the game thread right before
// BeginDeferred, read and cleared in the interceptor, which can run on a parallel-anim worker.
// The same atomic shape as npc_sync's.
std::atomic<void*> g_incomingWorldActorClass{nullptr};

// The observer-install latches; idempotent re-Install, read on a worker thread.
std::atomic<bool> g_postObserverInstalled{false};
std::atomic<bool> g_destroyObserverInstalled{false};

// The canonical owner of every WorldActor element; a process holds host elements or client
// mirrors, never both, as with NPCs.
using coop::element::WaMirrors;   // canonical accessor (coop/element/mirror_managers.h)

// The host-side reverse lookup, live actor to eid, the destroy gate. Guarded, since the POST
// and the destroy PRE run on parallel-anim workers; a leaf lock, never nested under the
// registry mutex (the destroy path releases it before the take).
std::mutex g_actorToWaIdMutex;
std::unordered_map<void*, coop::element::ElementId> g_actorToWaId;

// The thread-local pending-spawn slot, correlated by the params pointer, the token npc_sync
// uses too: the engine allocates a fresh frame per call, so nested non-WA calls cannot
// collide.
struct PendingWaSpawn {
    coop::element::ElementId eid;
    const void* paramsPtr;
};
thread_local PendingWaSpawn t_pendingWa{coop::element::kInvalidId, nullptr};

// The exact class-name allowlist match for the host interceptor: no allocation, no array walk,
// no race. The class name is the leaf name, the FindClass key.
bool IsAllowlistedClass(void* cls) {
    if (!cls) return false;
    const auto& nm = R::NameOf(cls);
    for (size_t i = 0; i < P::name::kWorldActorAllowlistSize; ++i)
        if (R::NameEquals(nm, P::name::kWorldActorAllowlist[i])) return true;
    return false;
}

// The wire class-name trust gate for the client receiver.
bool IsAllowlistedClassNameW(const std::wstring& nm) {
    for (size_t i = 0; i < P::name::kWorldActorAllowlistSize; ++i)
        if (nm == P::name::kWorldActorAllowlist[i]) return true;
    return false;
}

// The birth blob, one helper for both producers. The blob is opaque to this lane (the
// receiving class decodes its own bytes), and a class with nothing to carry ships a zero
// length, which the receiver reads as leave the CDO alone; a class that cannot be read logs
// instead, so zero can never mean both nothing-to-carry and read-failed. The coin's points
// are the only birth value this lane carries; piramid2_C's spawner reference and
// soltomiaCleaning_C's door-jam names are set in the deferred window and not carried, with
// unmeasured consequences for those mirrors. Takes the UClass rather than a rendered name:
// both call sites hold the class, and rendering it cost an engine string per element on the
// connect snapshot, which the repair path re-fires per slot.
void FillBirthBlob(coop::net::WorldActorSpawnPayload& p, void* cls, void* actor) {
    p.birthLen = 0;
    if (!actor || !coop::coingun_sync::IsCoinClass(cls)) return;
    const int32_t pts = coop::coingun_sync::ReadCoinPoints(actor);
    if (pts < 0) {
        UE_LOGW("world-actor: baocoin_C eid=%u -- points UNREADABLE, sending no birth content. The "
                "mirror will be born at the CDO default and paint the wrong colour; this is a "
                "reflection failure, not an absent value.", p.elementId);
        return;
    }
    static_assert(sizeof(pts) <= sizeof(p.birth), "the coin's birth value must fit the blob");
    std::memcpy(p.birth, &pts, sizeof(pts));
    p.birthLen = static_cast<uint8_t>(sizeof(pts));
}

// The FTransform spawn param into the payload: the quaternion at 0, the translation at 0x10,
// the scale at 0x20, the same math as npc_sync's interceptor. The piramid spawner passes scale
// 2, and losing it half-sizes the mirror.
void ReadSpawnXform(const void* params, coop::net::WorldActorSpawnPayload& p) {
    if (g_spawnXformParamOff < 0) return;
    const uint8_t* xf = reinterpret_cast<const uint8_t*>(params) + g_spawnXformParamOff;
    const float qx = *reinterpret_cast<const float*>(xf + 0);
    const float qy = *reinterpret_cast<const float*>(xf + 4);
    const float qz = *reinterpret_cast<const float*>(xf + 8);
    const float qw = *reinterpret_cast<const float*>(xf + 12);
    p.locX = *reinterpret_cast<const float*>(xf + 0x10);
    p.locY = *reinterpret_cast<const float*>(xf + 0x14);
    p.locZ = *reinterpret_cast<const float*>(xf + 0x18);
    p.scaleX = *reinterpret_cast<const float*>(xf + 0x20);
    p.scaleY = *reinterpret_cast<const float*>(xf + 0x24);
    p.scaleZ = *reinterpret_cast<const float*>(xf + 0x28);
    const float sinp = 2.f * (qw * qy - qz * qx);
    const float sinp_c = sinp > 1.f ? 1.f : (sinp < -1.f ? -1.f : sinp);
    constexpr float kRadToDeg = 57.29577951308232f;
    p.rotPitch = std::asin(sinp_c) * kRadToDeg;
    p.rotYaw   = std::atan2(2.f * (qw * qz + qx * qy), 1.f - 2.f * (qy * qy + qz * qz)) * kRadToDeg;
    p.rotRoll  = std::atan2(2.f * (qw * qx + qy * qz), 1.f - 2.f * (qx * qx + qy * qy)) * kRadToDeg;
}

// The POST observer on BeginDeferredSpawnFromClass: bind the returned actor into the
// WorldActor the PRE interceptor allocated, correlated by the params pointer.
void WorldActorSpawn_POST(void* /*self*/, void* /*function*/, void* params) {
    if (!params || g_spawnReturnParamOff < 0) return;
    if (t_pendingWa.paramsPtr != params) {
        if (t_pendingWa.eid != coop::element::kInvalidId && t_pendingWa.paramsPtr != nullptr) {
            UE_LOGW("world-actor[host POST]: params mismatch with pending eid=%u -- outer WA Element "
                    "may be ORPHANED if its own POST never fires", t_pendingWa.eid);
        }
        return;
    }
    const coop::element::ElementId eid = t_pendingWa.eid;
    t_pendingWa = {coop::element::kInvalidId, nullptr};  // consume
    if (eid == coop::element::kInvalidId) return;
    void* spawnedActor = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(params) + g_spawnReturnParamOff);
    if (!spawnedActor) {
        coop::element::RetireMirror(eid);
        UE_LOGW("world-actor[host POST]: BeginDeferredSpawn returned null for eid=%u -- released", eid);
        return;
    }
    auto* el = coop::element::Registry::Get().Get(eid);
    if (!el) {
        UE_LOGW("world-actor[host POST]: eid=%u not in Registry (disconnect-race?) -- actor %p ORPHANED",
                eid, spawnedActor);
        return;
    }
    if (el->IsBeingDeleted()) {
        UE_LOGW("world-actor[host POST]: eid=%u being-deleted (destroy race) -- skipping bind", eid);
        return;
    }
    el->SetActor(spawnedActor, R::InternalIndexOf(spawnedActor));
    {
        std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
        g_actorToWaId[spawnedActor] = eid;
    }
    UE_LOGI("world-actor[host POST]: bound actor=%p to WorldActor eid=%u typeName='%s'",
            spawnedActor, eid, el->GetTypeName().c_str());
}

// The K2_DestroyActor PRE observer: an O(1) hash gate on the reverse map; a hit releases the
// Element and broadcasts the destroy.
void WorldActorDestroy_PRE(void* self, void* /*function*/, void* /*params*/) {
    if (!self) return;
    coop::element::ElementId eid = coop::element::kInvalidId;
    {
        std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
        auto it = g_actorToWaId.find(self);
        if (it == g_actorToWaId.end()) return;  // not a WA we track
        eid = it->second;
        g_actorToWaId.erase(it);
    }
    coop::element::RetireMirror(eid);
    UE_LOGI("world-actor[host destroy PRE]: actor=%p WorldActor eid=%u released (deferred)", self, eid);
    auto* s = LoadSession();
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) return;
    coop::net::EntityDestroyPayload p{};
    p.elementId = static_cast<uint32_t>(eid);
    if (!s->SendReliable(coop::net::ReliableKind::WorldActorDestroy, &p, sizeof(p)))
        UE_LOGW("world-actor[host destroy PRE]: SendReliable(WorldActorDestroy) failed for eid=%u", eid);
}

bool WorldActorSuppress_Interceptor(void* self, void* params) {
    (void)self;  // self = the UGameplayStatics CDO
    if (!params || g_spawnActorClassParamOff < 0) return false;
    auto* s = LoadSession();
    // Tracking is hosting-gated: the host branch runs with or without peers, since a WA spawned
    // while the host is alone must be tracked for the join connect-snapshot to deliver it; only
    // the broadcast inside is connected-gated. The client suppress branch still requires a live
    // connection.
    if (!s) return false;

    if (s->role() == coop::net::Role::Host) {
        if (g_disabledThisProcess.load(std::memory_order_acquire)) return false;
        void* actorClass = *reinterpret_cast<void**>(
            reinterpret_cast<uint8_t*>(params) + g_spawnActorClassParamOff);
        if (!actorClass || !IsAllowlistedClass(actorClass)) return false;  // not a WA; let it run

        coop::net::WorldActorSpawnPayload p{};
        // This producer runs before BeginDeferred and holds the params and the class, never an
        // actor, so it cannot carry a birth value, and the zero length is correct: even the
        // matching POST fires before FinishSpawningActor, and the value is written in between. No
        // birth-carrying class reaches this path (a sale's BeginDeferred is a math call the
        // interceptor cannot see, and the coins arrive through HostEnrollExSpawn); the check makes
        // the invariant say so itself, so a second birth-carrying class cannot regress in silence.
        if (coop::coingun_sync::IsCoinClass(actorClass)) {
            UE_LOGE("world-actor[host PRE]: a birth-value class reached the PE author, which cannot "
                    "carry its birth value -- this mirror will be born at the CDO default and render "
                    "wrong. A spawn path exists that the EX_CallMath census missed.");
        }
        ReadSpawnXform(params, p);
        const std::wstring cls = R::ToString(R::NameOf(actorClass));
        p.className.len = 0;
        for (size_t i = 0; i < cls.size() && i < 63; ++i)
            p.className.data[p.className.len++] = static_cast<char>(cls[i]);

        auto wa = std::make_unique<coop::element::WorldActor>();
        std::string typeName8;
        for (size_t i = 0; i < cls.size() && i < 63; ++i) typeName8.push_back(static_cast<char>(cls[i]));
        wa->SetTypeName(std::move(typeName8));
        const coop::element::ElementId eid =
            WaMirrors().AllocAndInstall(std::move(wa), /*isHost=*/true);
        if (eid == coop::element::kInvalidId) {
            UE_LOGW("world-actor[host]: AllocAndInstall kInvalidId for '%ls' -- skipping broadcast",
                    cls.c_str());
            return false;
        }
        p.elementId = static_cast<uint32_t>(eid);
        t_pendingWa = {eid, params};  // for the matching POST (same thread, same call)
        UE_LOGI("world-actor[host]: tracked WorldActorSpawn class='%ls' eid=%u loc=(%.0f,%.0f,%.0f) "
                "rot=(p=%.1f y=%.1f r=%.1f)", cls.c_str(), p.elementId, p.locX, p.locY, p.locZ,
                p.rotPitch, p.rotYaw, p.rotRoll);
        // Alone-host spawns are delivered by the join connect-snapshot instead.
        if (s->connected() &&
            !s->SendReliable(coop::net::ReliableKind::WorldActorSpawn, &p, sizeof(p))) {
            UE_LOGW("world-actor[host]: SendReliable(WorldActorSpawn) failed -- eid=%u not broadcast",
                    p.elementId);
        }
        return false;  // host spawns normally (pass-through)
    }

    if (s->role() != coop::net::Role::Client || !s->connected()) return false;
    void* actorClass = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(params) + g_spawnActorClassParamOff);
    if (!actorClass) return false;

    // The bypass slot: a wire-received materialisation set the class right before its own
    // BeginDeferred; consume it (an atomic read-and-clear) and let the spawn through.
    void* expected = actorClass;
    if (g_incomingWorldActorClass.compare_exchange_strong(
            expected, nullptr, std::memory_order_acq_rel, std::memory_order_acquire)) {
        UE_LOGI("world-actor-suppress[client]: allow-through wire spawn for class=%p (bypass consumed)",
                actorClass);
        return false;
    }
    // Defence in depth: a client should never fire an event locally (its scheduler is dormant),
    // but an allowlisted WA that does spawn locally is suppressed; the host streams the
    // authoritative one.
    if (IsAllowlistedClass(actorClass)) {
        UE_LOGI("world-actor-suppress[client]: skipping BeginDeferred for allowlisted WA class=%p",
                actorClass);
        if (g_spawnReturnParamOff >= 0)
            *reinterpret_cast<void**>(
                reinterpret_cast<uint8_t*>(params) + g_spawnReturnParamOff) = nullptr;
        return true;  // SKIP the original
    }
    return false;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_installed.load(std::memory_order_acquire)) return;
    // The unresolved-window retries are throttled, since a class miss walks the object array. Unlike
    // npc_sync this waits only for the engine-core spawn path, not the actor classes, so it
    // resolves promptly.
    static int s_retry = 0;
    if (s_retry > 0) { --s_retry; return; }

    void* gsCls = R::FindClass(P::name::GameplayStaticsClass);
    if (!gsCls) { s_retry = 60; return; }
    const ue_wrap::facts::Resolved spawn = ue_wrap::facts::Resolve(kRowBeginDeferredSpawn);
    void* fn = spawn.Fn();
    if (!fn) {
        UE_LOGW("world-actor: %ls.%ls UFunction not found -- disabled permanently",
                P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn);
        g_installed.store(true, std::memory_order_release);
        return;
    }
    const int32_t classOff = R::FindParamOffset(fn, L"ActorClass");
    const int32_t retOff   = R::FindParamOffset(fn, L"ReturnValue");
    if (classOff < 0 || retOff < 0) {
        UE_LOGW("world-actor: BeginDeferred params not found (ActorClass=%d ReturnValue=%d) -- disabled",
                classOff, retOff);
        g_installed.store(true, std::memory_order_release);
        return;
    }
    const int32_t xformOff = R::FindParamOffset(fn, L"SpawnTransform");  // may be -1 (position-less spawns still work)
    void* finishFn = R::FindFunction(gsCls, P::name::FinishSpawningActorFn);
    void* gsCdo    = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    const ue_wrap::facts::Resolved destroy = ue_wrap::facts::Resolve(kRowK2DestroyActor);
    void* destroyFn = destroy.Fn();
    if (!finishFn || !gsCdo || !destroyFn) {
        // The lifecycle cannot close without K2_DestroyActor, and the client materialise needs
        // finish and the CDO; without a guaranteed destroy observer Elements would leak, so the
        // process is disabled (the WA still spawns locally on the host; it just does not sync).
        g_disabledThisProcess.store(true, std::memory_order_release);
        g_installed.store(true, std::memory_order_release);
        UE_LOGE("world-actor: cannot resolve finish/CDO/K2_DestroyActor (finish=%p cdo=%p destroy=%p) "
                "-- WorldActor sync DISABLED for process lifetime", finishFn, gsCdo, destroyFn);
        return;
    }
    g_spawnFn = fn;
    g_spawnActorClassParamOff = classOff;
    g_spawnReturnParamOff = retOff;
    g_spawnXformParamOff = xformOff;
    g_finishSpawnFn = finishFn;
    g_gsCdo = gsCdo;
    g_k2DestroyFn = destroyFn;

    // Atomic two-observer registration (the POST binds the actor, the destroy PRE closes the
    // lifecycle): if either fails the other is rolled back, so a half-installed state does not
    // burn an observer slot.
    if (!g_postObserverInstalled.load(std::memory_order_acquire) ||
        !g_destroyObserverInstalled.load(std::memory_order_acquire)) {
        const bool postOk = GT::RegisterPostObserver(spawn, &WorldActorSpawn_POST);
        if (!postOk) {
            g_disabledThisProcess.store(true, std::memory_order_release);
            UE_LOGE("world-actor: RegisterPostObserver FAILED (table full) -- WA sync DISABLED");
        } else if (!GT::RegisterPreObserver(destroy, &WorldActorDestroy_PRE)) {
            GT::UnregisterObservers(fn, &WorldActorSpawn_POST);
            g_disabledThisProcess.store(true, std::memory_order_release);
            UE_LOGE("world-actor: RegisterPreObserver FAILED for K2_DestroyActor -- WA sync DISABLED "
                    "+ rolled back POST");
        } else {
            g_postObserverInstalled.store(true, std::memory_order_release);
            g_destroyObserverInstalled.store(true, std::memory_order_release);
            UE_LOGI("world-actor: registered POST (actor bind) + K2_DestroyActor PRE (lifecycle close)");
        }
    }

    g_installed.store(true, std::memory_order_release);
    if (g_disabledThisProcess.load(std::memory_order_acquire)) {
        UE_LOGW("world-actor: lifecycle observer install FAILED -- skipping interceptor registration");
        return;
    }
    // A second interceptor on BeginDeferred, conflict-free with npc_sync's: disjoint allowlists,
    // each fires, the matching one acts, and both return false on the host so the spawn proceeds.
    GT::RegisterInterceptor(spawn, &WorldActorSuppress_Interceptor);
    UE_LOGI("world-actor: installed interceptor + observers on %ls.%ls (ActorClass@%d Return@%d Xform@%d; "
            "%zu allowlisted names; NAME-matched, lazy-load-safe)",
            P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn,
            classOff, retOff, xformOff, P::name::kWorldActorAllowlistSize);
}

bool IsInstalled() { return g_installed.load(std::memory_order_acquire); }

void ClearMirrorActors();   // defined below with the mirror-set helpers

void OnDisconnect() {
    // A host whose last client left lives on: its world actors and the destroy gate's reverse map stay,
    // and only the poses the peers were last sent go (MTA: CGame::QuitPlayer deletes the player's element
    // alone, reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:1596). A client and a session that
    // ended (the net_pump teardown runs once it no longer runs) drain below, as does the drill's red arm.
    auto* const live = LoadSession();
    const bool hostLivesOn = live && live->running() && live->role() == coop::net::Role::Host;
    if (hostLivesOn) coop::dev::wa_keep_drill::NoteHostAlone();
    if (hostLivesOn && !coop::dev::wa_keep_drill::KeepIsOff()) {
        std::vector<coop::element::WorldActor*> held;
        WaMirrors().Snapshot(held);
        for (coop::element::WorldActor* el : held) if (el) el->ForgetSentPose();
        UE_LOGI("world-actor: the last client left -- %zu tracked WorldActor element(s) stay with the host", held.size());
        return;
    }
    // Drain the WorldActor manager: K2_DestroyActor only the client mirror actors; the host's real
    // elements are release-only, and the real actors stay in the host world.
    std::vector<coop::element::WorldActor*> snap;
    WaMirrors().Snapshot(snap);
    size_t nMirrors = 0, nHost = 0, nK2 = 0;
    for (coop::element::WorldActor* el : snap) {
        if (!el) continue;
        if (!el->IsMirror()) { ++nHost; continue; }
        ++nMirrors;
        void* actor = el->GetActor();
        // IsLiveByIndex, not plain IsLive: a teardown drain of a cached mirror actor followed by a
        // K2_DestroyActor call is exactly the recycled-slot shape, where a foreign live occupant
        // passes IsLive and the call runs on the wrong object. The WorldActor stores its index.
        if (actor && g_k2DestroyFn && R::IsLiveByIndex(actor, el->GetInternalIdx())) {
            R::CallFunction(actor, g_k2DestroyFn, nullptr);  // K2_DestroyActor (game thread)
            ++nK2;
        }
    }
    ClearMirrorActors();   // the raw-pointer mirror set must not outlive the mirrors
    const size_t total = WaMirrors().DrainAll();
    if (total > 0)
        UE_LOGI("world-actor: drained %zu WorldActor element(s) (%zu host release-only, %zu client "
                "mirror(s); K2 on %zu live mirror actor(s))", total, nHost, nMirrors, nK2);
    {
        std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
        g_actorToWaId.clear();
    }
    g_incomingWorldActorClass.store(nullptr, std::memory_order_release);
}

void TickPoseStream() {
    // Host only: read each live WA's transform each tick and publish one pose batch for the net
    // thread to fan out, so the client mirrors move; an empty batch clears it. Game thread. The
    // lifecycle runs while hosting, alone included, and only the publish is peer-dependent: a WA
    // tracked while alone that self-destroys while alone must dead-retire then, or the join
    // snapshot would iterate a corpse.
    auto* s = LoadSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    const bool connected = s->connected();

    static std::vector<coop::element::WorldActor*> elems;
    WaMirrors().Snapshot(elems);
    static std::vector<coop::net::WorldActorPoseSnapshot> batch;
    batch.clear();

    // The pose-walk dead-retire: a WA's event-end destroy is often a self K2_DestroyActor the PRE
    // observer never sees (a native self-call; piramid2_C's end branch is one). A bound actor that
    // reads dead here is terminal, so the lifecycle closes exactly as the PRE would: the
    // reverse-map erase, the retire, the destroy broadcast. An unbound element (the pre-POST
    // window) is not dead.
    struct DeadWa { void* actor; coop::element::ElementId eid; };
    std::vector<DeadWa> dead;

    int truncated = 0;
    for (coop::element::WorldActor* el : elems) {
        if (!el) continue;
        void* actor = el->GetActor();
        if (!actor) continue;                                    // unbound (pre-POST) -- not dead
        if (!R::IsLiveByIndex(actor, el->GetInternalIdx())) {    // bound + gone = self-destroyed
            dead.push_back({actor, el->GetId()});
            continue;
        }
        if (!connected) continue;  // no peers: lifecycle-only pass, no batch to build
        // The cap check comes first: the location and rotation reads are each a full ProcessEvent
        // dispatch with a heap allocation, so hoisting them above the check makes the walk cost two
        // dispatches per live WA per tick, unbounded in exactly the population this feature
        // creates, since coins never despawn.
        if (static_cast<int>(batch.size()) >= coop::net::kMaxWorldActorBatchEntries) { ++truncated; continue; }
        ue_wrap::FVector loc{};
        ue_wrap::FRotator rot{};
        if (!E::TryGetActorLocation(actor, loc) || !E::TryGetActorRotation(actor, rot)) continue;   // no pose this tick
        // The delta gate saves wire bytes, not slots: a resting actor is not re-sent. It runs after
        // the cap, so the sent pose is only recorded for a pose about to be batched; recorded
        // before truncation, an actor whose final resting tick was the truncated one would latch
        // that pose as sent and freeze its mirror mid-flight.
        if (!el->PoseChangedSinceLastSend(loc, rot)) continue;
        coop::net::WorldActorPoseSnapshot snap{};
        snap.elementId = static_cast<uint32_t>(el->GetId());
        snap.x = loc.X; snap.y = loc.Y; snap.z = loc.Z;
        snap.pitch = ue_wrap::NormalizeAxis(rot.Pitch);
        snap.yaw   = ue_wrap::NormalizeAxis(rot.Yaw);
        snap.roll  = ue_wrap::NormalizeAxis(rot.Roll);
        // The auxiliary yaw, the class-specific visible heading: piramid2_C keeps its root at yaw 0
        // and turns its movement arrow instead (the anim blueprint orients the body off it), so
        // that is streamed, including the post-stop easing no position delta can see. Other
        // classes: facing is the actor yaw.
        snap.auxYaw = snap.yaw;
        if (el->GetTypeName() == "piramid2_C") {
            float hy = 0.f;
            if (coop::piramid_sync::ReadHostHeadingYaw(actor, hy))
                snap.auxYaw = ue_wrap::NormalizeAxis(hy);
            // The head axis, the idle look target; zeros when unresolved, which the client apply
            // treats as no value.
            coop::piramid_sync::ReadHostRelLook(actor, snap.auxX, snap.auxY, snap.auxZ);
            // The chase axis, the live wisp-target identity (0 is idle); the mirror selects the
            // native chase look-at branch with it.
            snap.auxTargetEid = coop::piramid_sync::ReadHostWispTargetEid(actor);
        }
        batch.push_back(snap);
    }
    for (const DeadWa& d : dead) {
        {
            std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
            g_actorToWaId.erase(d.actor);
        }
        coop::element::RetireMirror(d.eid);
        UE_LOGI("world-actor[host dead-retire]: eid=%u actor no longer live (PE-invisible "
                "self-destroy) -- released%s", static_cast<uint32_t>(d.eid),
                connected ? " + broadcasting destroy" : " (alone: nothing to broadcast)");
        if (!connected) continue;  // a joiner never learned this eid -- no destroy to send
        coop::net::EntityDestroyPayload dp{};
        dp.elementId = static_cast<uint32_t>(d.eid);
        if (!s->SendReliable(coop::net::ReliableKind::WorldActorDestroy, &dp, sizeof(dp)))
            UE_LOGW("world-actor[host dead-retire]: SendReliable(WorldActorDestroy) failed for eid=%u",
                    static_cast<uint32_t>(d.eid));
    }
    // The host-read trace, 1 Hz while anything streams: the exact coordinates this tick read off
    // each live actor, what the net thread serialises. If these move while the client's applied
    // pose does not, the break is downstream; if they are frozen at spawn, the host read is the
    // break.
    if (!batch.empty()) {
        static long long s_lastReadTraceMs = 0;
        const long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (nowMs - s_lastReadTraceMs >= 1000) {
            s_lastReadTraceMs = nowMs;
            for (const auto& snap : batch)
                UE_LOGI("[WA-TRACE host-read] eid=%u loc=(%.0f,%.0f,%.0f) yaw=%.1f aux=%.1f (n=%zu connected=%d)",
                        snap.elementId, snap.x, snap.y, snap.z, snap.yaw, snap.auxYaw, batch.size(), connected ? 1 : 0);
        }
    }
    if (!connected) return;  // publish is peer-dependent
    if (truncated > 0) {
        static bool s_warned = false;
        if (!s_warned) { s_warned = true;
            UE_LOGW("world-actor-pose: >%d WAs this tick -- %d truncated (raise kMaxWorldActorBatchEntries)",
                    coop::net::kMaxWorldActorBatchEntries, truncated); }
    }
    static bool s_loggedFirst = false;
    if (!batch.empty() && !s_loggedFirst) { s_loggedFirst = true;
        UE_LOGI("world-actor-pose: streaming %zu WorldActor(s) -> peers (first batch)", batch.size()); }
    s->SetLocalWorldActorPoseBatch(batch);  // by const-ref copy; our static `batch` keeps its buffer
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    // Host only: re-send the spawn (class and current transform) for every already-spawned WA to a
    // freshly connected client, so a joiner mirrors actors that spawned before it joined. The
    // client's materialise is idempotent through the mirror manager.
    auto* s = LoadSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    if (peerSlot < 1) return;  // SendReliableToSlot range-validates the upper bound

    std::vector<coop::element::WorldActor*> elems;
    WaMirrors().Snapshot(elems);
    int sent = 0, unbound = 0, unread = 0;
    for (coop::element::WorldActor* el : elems) {
        if (!el) continue;
        void* actor = el->GetActor();
        if (!actor || !R::IsLiveByIndex(actor, el->GetInternalIdx())) { ++unbound; continue; }
        // A row at the origin or at a zero facing would misplace the joiner's mirror: an actor whose
        // location or rotation cannot be read is left out, named and counted.
        ue_wrap::FVector loc{};
        ue_wrap::FRotator rot{};
        if (!E::TryGetActorLocation(actor, loc) || !E::TryGetActorRotation(actor, rot)) {
            UE_LOGW("world-actor: connect-snapshot -- WA eid=%u left out for slot %d, its location or rotation "
                    "could not be read", static_cast<unsigned>(el->GetId()), peerSlot);
            ++unread;
            continue;
        }
        coop::net::WorldActorSpawnPayload p{};
        const std::string& tn = el->GetTypeName();
        p.className.len = 0;
        for (size_t i = 0; i < tn.size() && i < 63; ++i)
            p.className.data[p.className.len++] = tn[i];
        p.elementId = static_cast<uint32_t>(el->GetId());
        const auto scl = E::GetActorScale3D(actor);  // the piramid is scale 2
        p.locX = loc.X; p.locY = loc.Y; p.locZ = loc.Z;
        p.rotPitch = rot.Pitch; p.rotYaw = rot.Yaw; p.rotRoll = rot.Roll;
        p.scaleX = scl.X; p.scaleY = scl.Y; p.scaleZ = scl.Z;
        FillBirthBlob(p, R::ClassOf(actor), actor);
        // The late-join half of the birth instrument: without it this leg printed on the client
        // only, and a joiner's coins had no host-side value to pair against.
        if (coop::coingun_sync::IsCoinClass(R::ClassOf(actor))) {
            int32_t pts = -1;
            std::wstring mat;
            coop::coingun_sync::DescribeCoin(actor, pts, mat);
            UE_LOGI("world-actor[host snapshot]: baocoin_C eid=%u birthLen=%u points=%d mat='%ls' "
                    "-> slot %d", p.elementId, p.birthLen, pts,
                    mat.empty() ? L"<unresolved>" : mat.c_str(), peerSlot);
        }
        if (s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::WorldActorSpawn, &p, sizeof(p)))
            ++sent;
    }
    if (sent > 0 || unbound > 0 || unread > 0)
        UE_LOGI("world-actor: connect-snapshot -- sent %d existing WA(s) to slot %d (%zu element(s), "
                "%d unbound-skipped, %d unread-skipped)", sent, peerSlot, elems.size(), unbound, unread);
    coop::dev::wa_keep_drill::NoteConnectSnapshot(peerSlot, sent, elems.size());  // [dev] the keep drill's host verdict point
}

// Mirror identity and the materialisation window (see world_actor_sync.h).
namespace {
std::mutex g_mirrorActorsMu;
std::unordered_set<void*> g_mirrorActors;      // live wire-materialized mirrors on this peer
thread_local int t_materializeDepth = 0;       // nested is impossible today; a counter is still free
}  // namespace

bool IsMirroredActor(void* actor) {
    if (!actor) return false;
    std::lock_guard<std::mutex> lk(g_mirrorActorsMu);
    return g_mirrorActors.find(actor) != g_mirrorActors.end();
}

void ClearMirrorActors() {
    // The set is keyed on a raw pointer and is erased on a wire destroy; a disconnect or world
    // teardown K2-destroys the mirrors and drains the table, so it must clear here too, or a
    // recycled allocation matching a stale entry makes IsMirroredActor answer true for a
    // map-placed coin, which the coin gun then refuses to collect.
    std::lock_guard<std::mutex> lk(g_mirrorActorsMu);
    g_mirrorActors.clear();
}

void NoteMirrorActor(void* actor, bool add) {
    if (!actor) return;
    std::lock_guard<std::mutex> lk(g_mirrorActorsMu);
    if (add) g_mirrorActors.insert(actor);
    else     g_mirrorActors.erase(actor);
}

bool IsMaterializingMirror() { return t_materializeDepth > 0; }

// Thread-local alongside the depth, saved and restored rather than assigned, so a nested
// materialisation cannot leave the outer scope naming the inner one's eid.
thread_local unsigned int t_materializeEid = 0;
thread_local void* t_materializeActor = nullptr;

unsigned int MaterializingEid() { return t_materializeDepth > 0 ? t_materializeEid : 0u; }
void* MaterializingActor()      { return t_materializeDepth > 0 ? t_materializeActor : nullptr; }
void NoteMaterializingActor(void* actor) {
    if (t_materializeDepth > 0) t_materializeActor = actor;
}

MaterializeScope::MaterializeScope(unsigned int eid)
    : prevEid_(t_materializeEid), prevActor_(t_materializeActor) {
    ++t_materializeDepth;
    t_materializeEid   = eid;
    t_materializeActor = nullptr;   // not produced yet -- BeginDeferred publishes it
}
MaterializeScope::~MaterializeScope() {
    --t_materializeDepth;
    t_materializeEid   = prevEid_;
    t_materializeActor = prevActor_;
}

unsigned int HostEnrollExSpawn(void* actor) {
    // Hosting-gated, not connected-gated: a WA spawned while the host is alone must still be
    // tracked, since the join snapshot delivers it to a later joiner; only the broadcast is
    // peer-dependent.
    auto* s = LoadSession();
    if (!s || s->role() != coop::net::Role::Host) return 0;
    if (!g_installed.load(std::memory_order_acquire) ||
        g_disabledThisProcess.load(std::memory_order_acquire)) return 0;
    if (!actor) return 0;
    void* cls = R::ClassOf(actor);
    if (!cls || !IsAllowlistedClass(cls)) return 0;
    {
        // Dedup against the interceptor-and-POST path: a dispatched spawn was already bound there.
        std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
        auto it = g_actorToWaId.find(actor);
        if (it != g_actorToWaId.end()) return static_cast<unsigned int>(it->second);
    }
    // An actor whose location or rotation cannot be read is not enrolled, before any element is made
    // for it: no spawn or snapshot row could place it. Post-Finish: the drain runs next pump tick.
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (!E::TryGetActorLocation(actor, loc) || !E::TryGetActorRotation(actor, rot)) {
        UE_LOGW("world-actor[host ex-enroll]: actor %p not enrolled -- its location or rotation could not be read",
                actor);
        return 0;
    }
    const std::wstring clsW = R::ToString(R::NameOf(cls));
    auto wa = std::make_unique<coop::element::WorldActor>();
    std::string typeName8;
    for (size_t i = 0; i < clsW.size() && i < 63; ++i) typeName8.push_back(static_cast<char>(clsW[i]));
    wa->SetTypeName(std::move(typeName8));
    const coop::element::ElementId eid = WaMirrors().AllocAndInstall(std::move(wa), /*isHost=*/true);
    if (eid == coop::element::kInvalidId) {
        UE_LOGW("world-actor[host ex-enroll]: AllocAndInstall kInvalidId for '%ls' -- skipped",
                clsW.c_str());
        return 0;
    }
    coop::element::WorldActor* el = WaMirrors().Get(eid);
    if (!el) {
        UE_LOGW("world-actor[host ex-enroll]: eid=%u vanished post-alloc (disconnect race?)", eid);
        return 0;
    }
    el->SetActor(actor, R::InternalIndexOf(actor));
    {
        std::lock_guard<std::mutex> lk(g_actorToWaIdMutex);
        g_actorToWaId[actor] = eid;
    }
    coop::net::WorldActorSpawnPayload p{};
    p.elementId = static_cast<uint32_t>(eid);
    p.className.len = 0;
    for (size_t i = 0; i < clsW.size() && i < 63; ++i)
        p.className.data[p.className.len++] = static_cast<char>(clsW[i]);
    const auto scl = E::GetActorScale3D(actor);    // the deferred actor carries the spawner's scale
    p.locX = loc.X; p.locY = loc.Y; p.locZ = loc.Z;
    p.rotPitch = rot.Pitch; p.rotYaw = rot.Yaw; p.rotRoll = rot.Roll;
    p.scaleX = scl.X; p.scaleY = scl.Y; p.scaleZ = scl.Z;
    FillBirthBlob(p, cls, actor);
    // The host half of the birth instrument, once per enrolled WA keyed by eid, pairing with the
    // client's materialise line. Both halves print the material as well as the points: the
    // producer and the instrument read the points through the same offset, so a wrong read would
    // print agreement while the two coins drew differently; the material is independent evidence,
    // painted by the game from the real value.
    if (clsW == L"baocoin_C") {
        int32_t pts = -1;
        std::wstring mat;
        coop::coingun_sync::DescribeCoin(actor, pts, mat);
        UE_LOGI("world-actor[host ex-enroll]: '%ls' eid=%u at (%.0f,%.0f,%.0f) scale=(%.2f,%.2f,%.2f) "
                "birthLen=%u points=%d mat='%ls' (EX_CallMath BeginDeferred, source-gated catch)",
                clsW.c_str(), eid, loc.X, loc.Y, loc.Z, scl.X, scl.Y, scl.Z, p.birthLen, pts,
                mat.empty() ? L"<unresolved>" : mat.c_str());
    } else {
        UE_LOGI("world-actor[host ex-enroll]: '%ls' eid=%u at (%.0f,%.0f,%.0f) scale=(%.2f,%.2f,%.2f) "
                "(EX_CallMath BeginDeferred, source-gated catch)", clsW.c_str(), eid, loc.X, loc.Y,
                loc.Z, scl.X, scl.Y, scl.Z);
    }
    // Broadcast only with peers present; an alone-host enroll is delivered by the join snapshot,
    // and a peer-less send would only warn.
    if (s->connected()) {
        if (s->SendReliable(coop::net::ReliableKind::WorldActorSpawn, &p, sizeof(p)))
            coop::ufo_sync::OnHostSpawnSent(actor, eid);  // an ambient UFO's rolled path follows its spawn, in order
        else
            UE_LOGW("world-actor[host ex-enroll]: SendReliable(WorldActorSpawn) failed for eid=%u "
                    "(element kept; the connect snapshot can still deliver it)", eid);
    }
    return static_cast<unsigned int>(eid);
}

// The client half (the spawn and destroy receivers and the client tick) lives in
// world_actor_mirror.cpp; the shared internals are in world_actor_detail.h, implemented
// below: this TU owns the session pointer, the resolved spawn path and the bypass slot.

const ue_wrap::class_resolve::Family& WorldActorFamily() {
    static const ue_wrap::class_resolve::Family family{L"world actor", P::name::kWorldActorAllowlist,
                                                       P::name::kWorldActorAllowlistSize, &IsAllowlistedClass};
    return family;
}

namespace detail {

coop::net::Session* Session() { return LoadSession(); }

SpawnPath GetSpawnPath() {
    return SpawnPath{g_spawnFn, g_finishSpawnFn, g_gsCdo, g_spawnReturnParamOff, g_k2DestroyFn};
}

void SetIncomingClass(void* cls) {
    g_incomingWorldActorClass.store(cls, std::memory_order_release);
}

void ClearIncomingClass() {
    g_incomingWorldActorClass.store(nullptr, std::memory_order_release);
}

bool IsAllowlistedClassNameW(const std::wstring& nm) {
    return coop::world_actor_sync::IsAllowlistedClassNameW(nm);
}

}  // namespace detail

}  // namespace coop::world_actor_sync
