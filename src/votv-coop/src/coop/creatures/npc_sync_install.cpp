// coop/creatures/npc_sync_install.cpp -- the staged reflection resolve and the observer and
// interceptor registration of the NPC spawn seam, plus its readiness and refs surface. Owns
// the install-side state: the installed latch and the resolve caches. The shared globals the
// seam's hot paths read (the three param offsets and the disabled flag) are defined here and
// declared in npc_sync_internal.h; the three ProcessEvent callbacks this file registers are
// defined in npc_sync.cpp. Game thread only: Install runs from the pump tick at world-up.

#include "coop/creatures/npc_sync.h"
#include "npc_sync_internal.h"  // the shared globals (defined below) + the 3 callback decls

#include "coop/creatures/npc_mirror.h"      // ClientRefs / SetClientRefs (receiver-side cache push)
#include "coop/creatures/npc_world_enum.h"  // InstallExSpawnCatch (the EX_CallMath spawn catch)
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

// Install-owned state; the globals npc_sync_internal.h declares are the shared subset, defined
// here and read by the seam.

// Idempotency: once installed, or permanently failed, Install short-circuits. Atomic: Install
// runs on the game thread, and the interceptor and observer paths read it indirectly through
// latches that depend on Install having completed.
std::atomic<bool> g_installed{false};

void* g_npcSpawnFn = nullptr;
int32_t g_npcSpawnActorClassParamOff = -1;
int32_t g_npcSpawnReturnParamOff = -1;
int32_t g_npcSpawnXformParamOff = -1;  // SpawnTransform; cached at Install time

// The finish-spawn function and the GameplayStatics CDO, kept for the dev spawn tool's refs
// (GetDevSpawnRefs); the receivers read their own copies in npc_mirror.
void* g_installCacheFinishSpawnFn = nullptr;
void* g_installCacheGsCdo = nullptr;

// True after Install permanently gave up registering one of the lifecycle observers (the table
// was full). The PRE path gates host-side EntitySpawn broadcasts on it, so a partial-lifecycle
// install never leaks Npc Elements, allocated by PRE and never bound or destroyed.
std::atomic<bool> g_npcSyncDisabledThisProcess{false};

bool IsInstalled() {
    // True once Install's attempt completed, so it stops retrying, also on a broken build (the
    // deferred-spawn UFunction or its params unresolvable). Deliberately ignores the disabled
    // flag: callers must not block unrelated prop or door replay on the NPC interceptor being live.
    return g_installed.load(std::memory_order_acquire);
}

void Install(coop::net::Session* session) {
    SetSession(session);  // cache (caller guarantees outlives us)
    if (g_installed.load(std::memory_order_acquire)) return;
    // The throttle guard: every Find call below walks the object array with a string allocation
    // per entry, so retries are bounded to about one per half second during the unresolved window.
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
        UE_LOGW("npc-suppress: %ls.%ls UFunction not found -- disabled permanently",
                P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn);
        g_installed.store(true, std::memory_order_release);
        return;
    }
    const int32_t classOff = R::FindParamOffset(fn, L"ActorClass");
    if (classOff < 0) {
        UE_LOGW("npc-suppress: %ls.%ls 'ActorClass' param not found (BP recook?) -- disabled",
                P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn);
        g_installed.store(true, std::memory_order_release);
        return;
    }
    const int32_t retOff = R::FindParamOffset(fn, L"ReturnValue");
    if (retOff < 0) {
        UE_LOGW("npc-suppress: %ls.%ls 'ReturnValue' param not found -- disabled",
                P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn);
        g_installed.store(true, std::memory_order_release);
        return;
    }
    const int32_t xformOff = R::FindParamOffset(fn, L"SpawnTransform");
    if (xformOff < 0) {
        UE_LOGW("npc-suppress: %ls.%ls 'SpawnTransform' param not found -- "
                "EntitySpawn broadcasts will lack position/rotation",
                P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn);
        // Do not bail: position-less spawns still work.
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
    g_npcSpawnActorClassParamOff = classOff;
    g_npcSpawnReturnParamOff = retOff;
    g_npcSpawnXformParamOff = xformOff;  // may be -1 if param missing; interceptor null-checks
    g_installCacheFinishSpawnFn = finishFn;
    g_installCacheGsCdo         = gsCdo;

    // The lifecycle observers go in before the interceptor: if either registration fails (the
    // observer table full), the disabled flag is set and the interceptor registration below is
    // skipped, so a permanent interceptor slot is not burnt for a system that cannot function.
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
    } else if (!ue_wrap::game_thread::RegisterPostObserver(spawnRow, &NpcSpawn_POST)) {
        g_npcSyncDisabledThisProcess.store(true, std::memory_order_release);
        UE_LOGE("npc-sync: RegisterPostObserver FAILED (observer table full) -- "
                "NPC sync DISABLED for process lifetime");
    } else if (!ue_wrap::game_thread::RegisterPreObserver(destroyRow, &NpcDestroy_PRE)) {
        // The destroy observer failed after POST succeeded: roll back POST, so it does not fire
        // forever for a disabled system.
        ue_wrap::game_thread::UnregisterObservers(fn, &NpcSpawn_POST);
        g_npcSyncDisabledThisProcess.store(true, std::memory_order_release);
        UE_LOGE("npc-sync: RegisterPreObserver FAILED for K2_DestroyActor "
                "(observer table full) -- NPC sync DISABLED + rolled back POST "
                "registration to free its slot");
    } else {
        UE_LOGI("npc-sync: registered POST observer for %ls.%ls (binds AActor* into Npc Element)",
                P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn);
        UE_LOGI("npc-sync: registered K2_DestroyActor PRE observer (Npc Element lifecycle close)");
    }

    // Register the PRE interceptor last, and only if both lifecycle observers succeeded: it
    // consumes a slot in the interceptor table, and if NPC sync is disabled for the session the
    // slot stays free for other subsystems. The client-side suppression the interceptor implements
    // is also useless without the host-side broadcast pipeline.
    g_installed.store(true, std::memory_order_release);
    if (g_npcSyncDisabledThisProcess.load(std::memory_order_acquire)) {
        UE_LOGW("npc-suppress: lifecycle observer install FAILED -- skipping interceptor "
                "registration entirely (NPC sync disabled for process lifetime; see prior "
                "[Error] lines)");
        return;
    }
    ue_wrap::game_thread::RegisterInterceptor(spawnRow, &NpcSuppress_Interceptor);
    UE_LOGI("npc-suppress: installed interceptor on %ls.%ls @ %p (ActorClass@%d, ReturnValue@%d, SpawnTransform@%d, lifecycle observers live)",
            P::name::GameplayStaticsClass, P::name::BeginDeferredSpawnFn,
            fn, classOff, retOff, xformOff);
    // The EX_CallMath spawn catch (the Func thunk, source-gated), installed under the same
    // lifecycle gate as the interceptor: an Element it enrols gets the identical destroy close.
    coop::npc_world_enum::InstallExSpawnCatch();
}

bool GetDevSpawnRefs(DevSpawnRefs& out) {
    // Valid only once Install resolved the GameplayStatics UFunctions and CDO; the deferred-spawn
    // function is the one the interceptor hooks.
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
    // full, so no guaranteed POST or destroy observer). The world enumeration gates on this and
    // IsInstalled before allocating any Npc Element, the same gate the interceptor uses, so it
    // never leaks an Element with no destroy observer to close it.
    return g_npcSyncDisabledThisProcess.load(std::memory_order_acquire);
}

}  // namespace coop::npc_sync
