// coop/creatures/npc_sync_install.cpp -- the staged reflection resolve and the registration of the
// NPC seam: the end-of-play subscription, the destroy observer and the spawn catch, plus the readiness
// and refs surface. Owns the install-side state: the installed latch, the disabled flag and the resolve
// caches. The destroy and end-of-play callbacks are defined in npc_sync.cpp. Game thread only: Install
// runs from the pump tick at world-up.

#include "coop/creatures/npc_sync.h"
#include "npc_sync_internal.h"  // the callbacks' declarations

#include "coop/creatures/npc_mirror.h"      // ClientRefs / SetClientRefs (receiver-side cache push)
#include "coop/creatures/npc_world_enum.h"  // InstallExSpawnCatch (the spawn catch)
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>

namespace coop::npc_sync {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;

UE_FACT_FN(kRowBeginDeferredSpawn, "npc_sync_install", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass",
           Declared);
UE_FACT_FN(kRowK2DestroyActor, "npc_sync_install", L"Actor", L"K2_DestroyActor", Declared);

namespace {

// Idempotency: once installed, or permanently failed, Install short-circuits. Atomic: Install
// runs on the game thread, and the observer paths read it indirectly through latches that depend
// on Install having completed.
std::atomic<bool> g_installed{false};

// The deferred-spawn function, the finish-spawn function and the GameplayStatics CDO, kept for the
// dev spawn tool's refs (GetDevSpawnRefs); the receivers read their own copies in npc_mirror.
void* g_npcSpawnFn = nullptr;
void* g_installCacheFinishSpawnFn = nullptr;
void* g_installCacheGsCdo = nullptr;

// True after Install permanently gave up registering the destroy observer (the table was full). The
// enrolment gates on it, so no Npc Element is made that nothing would close.
std::atomic<bool> g_npcSyncDisabledThisProcess{false};

}  // namespace

bool IsInstalled() {
    // True once Install's attempt completed, so it stops retrying, also on a broken build (the
    // deferred-spawn UFunction or its params unresolvable). Deliberately ignores the disabled
    // flag: callers must not block unrelated prop or door replay on the NPC lifecycle being live.
    return g_installed.load(std::memory_order_acquire);
}

void Install(coop::net::Session* session) {
    SetSession(session);  // cache (caller guarantees outlives us)
    // Subscribed at the first call, before every other lane's Npc handler: the seam hands an end to its
    // handlers in the order they subscribed, and the relay's host handler sends its zero after the
    // creature's EntityDestroy (coop/world/creature_event_relay_host.cpp, HostOnNpcEnd).
    static bool s_endsHeard = false;
    if (!s_endsHeard)
        s_endsHeard = coop::element::death_seam::Subscribe(coop::element::ElementType::Npc, &OnNpcEnd);
    if (g_installed.load(std::memory_order_acquire)) return;
    // The throttle guard: retries are bounded to about one per half second during the unresolved window.
    static int s_installRetryCountdown = 0;
    if (s_installRetryCountdown > 0) {
        --s_installRetryCountdown;
        return;
    }
    void* gsCls = R::FindClass(P::name::GameplayStaticsClass);
    if (!gsCls) {
        s_installRetryCountdown = 60;
        return;
    }
    const ue_wrap::facts::Resolved spawnRow = ue_wrap::facts::Resolve(kRowBeginDeferredSpawn);
    void* const fn = spawnRow.Fn();
    if (!fn) {
        UE_LOGW("npc-sync: %ls.%ls UFunction not found -- disabled permanently",
                P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn);
        g_installed.store(true, std::memory_order_release);
        return;
    }
    const int32_t retOff = R::FindParamOffset(fn, L"ReturnValue");
    if (retOff < 0) {
        UE_LOGW("npc-sync: %ls.%ls 'ReturnValue' param not found -- disabled",
                P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn);
        g_installed.store(true, std::memory_order_release);
        return;
    }
    // The receiver side, in npc_mirror: resolve the finish-spawn UFunction and the
    // GameplayStatics CDO, so the spawn receiver can materialise mirrors without re-walking the
    // object array on every host broadcast. Non-fatal if missing; the receiver null-checks each
    // field and logs.
    void* finishFn = R::FindFunction(gsCls, P::name::FinishSpawningActorFn);
    if (!finishFn) {
        UE_LOGW("npc-sync[receiver]: %ls.%ls UFunction not found -- client mirror "
                "materialization will be disabled (host EntitySpawn packets will be "
                "logged + dropped)",
                P::name::GameplayStaticsClass, P::name::FinishSpawningActorFn);
    }
    void* gsCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    if (!gsCdo) {
        UE_LOGW("npc-sync[receiver]: %ls CDO not found -- client mirror materialization "
                "will be disabled",
                P::name::GameplayStaticsClass);
    }
    g_npcSpawnFn = fn;
    g_installCacheFinishSpawnFn = finishFn;
    g_installCacheGsCdo         = gsCdo;

    void* actorCls = R::FindClass(P::name::ActorClassName);
    const ue_wrap::facts::Resolved destroyRow = ue_wrap::facts::Resolve(kRowK2DestroyActor);
    void* destroyFn = actorCls ? destroyRow.Fn() : nullptr;
    // The receiver-side cache owned by npc_mirror: the destroy receiver reuses the destroy
    // function on every host teardown, skipping an object-array walk per packet.
    coop::npc_mirror::ClientRefs refs{};
    refs.spawnFn             = fn;
    refs.finishSpawnFn       = finishFn;
    refs.gsCdo               = gsCdo;
    refs.spawnReturnParamOff = retOff;
    refs.k2DestroyFn         = destroyFn;
    coop::npc_mirror::SetClientRefs(refs);
    if (!actorCls || !destroyFn) {
        g_npcSyncDisabledThisProcess.store(true, std::memory_order_release);
        UE_LOGE("npc-sync: cannot resolve %ls.%ls (actorCls=%p destroyFn=%p) -- NPC sync "
                "DISABLED for process lifetime (Element lifecycle cannot close)",
                P::name::ActorClassName, P::name::DestroyActorFn, actorCls, destroyFn);
    } else if (!ue_wrap::game_thread::RegisterPreObserver(destroyRow, &NpcDestroy_PRE)) {
        g_npcSyncDisabledThisProcess.store(true, std::memory_order_release);
        UE_LOGE("npc-sync: RegisterPreObserver FAILED for K2_DestroyActor "
                "(observer table full) -- NPC sync DISABLED for process lifetime");
    } else {
        UE_LOGI("npc-sync: registered K2_DestroyActor PRE observer (Npc Element lifecycle close)");
    }

    g_installed.store(true, std::memory_order_release);
    // The spawn catch (the Func thunk) serves the world actors too, so it goes in even where the creatures' lifecycle
    // is disabled: its drain then leaves the creatures out.
    coop::npc_world_enum::InstallExSpawnCatch();
}

bool GetDevSpawnRefs(DevSpawnRefs& out) {
    // Valid only once Install resolved the GameplayStatics UFunctions and CDO; the deferred-spawn
    // function is the one the spawn catch watches.
    if (!g_installed.load(std::memory_order_acquire) || !g_npcSpawnFn ||
        !g_installCacheFinishSpawnFn || !g_installCacheGsCdo) {
        return false;
    }
    out.beginDeferredFn = g_npcSpawnFn;
    out.finishSpawnFn   = g_installCacheFinishSpawnFn;
    out.gsCdo           = g_installCacheGsCdo;
    return true;
}

bool IsHostNpcSyncDisabled() {
    // True if Install permanently disabled the host NPC lifecycle this process (the observer table
    // full, so no guaranteed destroy observer). The enrolment gates on this and IsInstalled before
    // allocating any Npc Element, so it never leaks an Element with no destroy observer to close
    // it.
    return g_npcSyncDisabledThisProcess.load(std::memory_order_acquire);
}

}  // namespace coop::npc_sync
