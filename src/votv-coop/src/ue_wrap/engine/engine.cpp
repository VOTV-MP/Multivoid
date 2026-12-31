#include "ue_wrap/engine/engine.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/core/sdk_profile.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

// The ExecuteConsoleCommand parameter frame (UE4.27 x64). The layout is fixed by the
// function's properties: an object pointer, then an FString, then an object pointer.
#pragma pack(push, 1)
struct ExecuteConsoleCommandParams {
    void* WorldContextObject;   // 0x00
    R::FString Command;         // 0x08  (Data ptr / Num / Max)
    void* SpecificPlayer;       // 0x18  (nullptr = the first local player)
};                              // size 0x20
#pragma pack(pop)
static_assert(sizeof(ExecuteConsoleCommandParams) == 0x20, "param frame layout");

// Resolved once: the CDO and the UFunction never move.
void* g_kslCdo = nullptr;
void* g_execFn = nullptr;

bool Resolve() {
    if (!g_kslCdo) g_kslCdo = R::FindClassDefaultObject(P::name::KismetSystemLibraryClass);
    if (g_kslCdo && !g_execFn) {
        if (void* cls = R::ClassOf(g_kslCdo)) {
            g_execFn = R::FindFunction(cls, P::name::ExecuteConsoleCommandFn);
        }
    }
    // The world context can become available later than the CDO; the centralised helper
    // re-resolves until found and drops a destroyed one.
    return g_kslCdo && g_execFn && GetWorldContext();
}

}  // namespace

bool ExecuteConsoleCommand(const wchar_t* command) {
    if (!command) return false;
    if (!Resolve()) {
        UE_LOGE("engine: ExecuteConsoleCommand unresolved (cdo=%p fn=%p world=%p)",
                g_kslCdo, g_execFn, GetWorldContext());
        return false;
    }

    // The command FString. ExecuteConsoleCommand takes a const reference and only reads it (it
    // forwards to the engine's exec), taking no ownership, so a local buffer is correct. The
    // engine's string count includes the null terminator.
    std::wstring buf(command);
    R::FString cmd{};
    cmd.Data = buf.data();
    cmd.Num = static_cast<int32_t>(buf.size()) + 1;
    cmd.Max = cmd.Num;

    ExecuteConsoleCommandParams params{};
    params.WorldContextObject = GetWorldContext();
    params.Command = cmd;
    params.SpecificPlayer = nullptr;

    const bool ok = R::CallFunction(g_kslCdo, g_execFn, &params);
    if (ok) {
        UE_LOGI("engine: console command issued: %ls", command);
    } else {
        UE_LOGE("engine: CallFunction failed for console command: %ls", command);
    }
    return ok;
}

namespace {
// The world-pause verbs (the pause guard). The GameplayStatics CDO and the two UFunctions are
// process-stable natives, latched once; separate from the spawn block's latch of the same
// CDO so the two concerns stay apart.
void* g_pauseGsCdo   = nullptr;
void* g_isPausedFn   = nullptr;  // UGameplayStatics::IsGamePaused(WorldContextObject)
void* g_setPausedFn  = nullptr;  // UGameplayStatics::SetGamePaused(WorldContextObject, bPaused)
void* g_getTimeFn    = nullptr;  // UGameplayStatics::GetTimeSeconds(WorldContextObject)
void* g_getDeltaFn   = nullptr;  // UGameplayStatics::GetWorldDeltaSeconds(WorldContextObject)

bool ResolvePauseFns() {
    if (g_pauseGsCdo && g_isPausedFn && g_setPausedFn) return true;
    if (!g_pauseGsCdo) g_pauseGsCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    if (g_pauseGsCdo) {
        void* cls = R::ClassOf(g_pauseGsCdo);
        if (cls) {
            if (!g_isPausedFn)  g_isPausedFn  = R::FindFunction(cls, L"IsGamePaused");
            if (!g_setPausedFn) g_setPausedFn = R::FindFunction(cls, L"SetGamePaused");
        }
    }
    return g_pauseGsCdo && g_isPausedFn && g_setPausedFn;
}
}  // namespace

bool IsGamePaused() {
    // False on any resolution miss; the pause guard then idles (never a false unpause).
    void* const ctx = GetWorldContext();
    if (!ResolvePauseFns() || !ctx) return false;
    ParamFrame f(g_isPausedFn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", ctx);
    if (!Call(g_pauseGsCdo, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

bool SetGamePaused(bool paused) {
    void* const ctx = GetWorldContext();
    if (!ResolvePauseFns() || !ctx) return false;
    ParamFrame f(g_setPausedFn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", ctx);
    f.Set<bool>(L"bPaused", paused);
    if (!Call(g_pauseGsCdo, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

bool TryGetWorldTimeSeconds(float& seconds) {
    seconds = 0.f;
    void* const ctx = GetWorldContext();
    if (!ctx) return false;
    if (!g_pauseGsCdo) g_pauseGsCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    if (!g_pauseGsCdo) return false;
    if (!g_getTimeFn) {
        if (void* cls = R::ClassOf(g_pauseGsCdo)) g_getTimeFn = R::FindFunction(cls, L"GetTimeSeconds");
    }
    if (!g_getTimeFn) return false;
    ParamFrame f(g_getTimeFn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", ctx);
    if (!Call(g_pauseGsCdo, f)) return false;
    seconds = f.Get<float>(L"ReturnValue");
    return true;
}

bool TryGetWorldDeltaSeconds(float& seconds) {
    seconds = 0.f;
    void* const ctx = GetWorldContext();
    if (!ctx) return false;
    if (!g_pauseGsCdo) g_pauseGsCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    if (!g_pauseGsCdo) return false;
    if (!g_getDeltaFn) {
        if (void* cls = R::ClassOf(g_pauseGsCdo)) g_getDeltaFn = R::FindFunction(cls, L"GetWorldDeltaSeconds");
    }
    if (!g_getDeltaFn) return false;
    ParamFrame f(g_getDeltaFn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", ctx);
    if (!Call(g_pauseGsCdo, f)) return false;
    seconds = f.Get<float>(L"ReturnValue");
    return true;
}

// Actor spawning and transform.
namespace {

void* g_actorClass = nullptr;  // the Actor UClass (owns K2_Get/SetActorLocation)
void* g_getLocFn = nullptr;
void* g_setLocFn = nullptr;
void* g_getFwdFn = nullptr;
void* g_getUpFn = nullptr;
void* g_getRotFn = nullptr;
void* g_getVelFn = nullptr;
void* g_setRotFn = nullptr;
void* g_setLocRotFn = nullptr;
void* g_setTickFn = nullptr;
void* g_isTickFn = nullptr;
void* g_getScaleFn = nullptr;
void* g_setScaleFn = nullptr;
void* g_setLifeFn = nullptr;
void* g_setHiddenFn = nullptr;     // SetActorHiddenInGame (visual-only; instant-world deferred-hide)
void* g_setCollisionFn = nullptr;  // SetActorEnableCollision (the Off mode of a mirror hide)

bool ResolveActorFns() {
    if (!g_actorClass) g_actorClass = R::FindClass(P::name::ActorClassName);
    if (g_actorClass) {
        if (!g_getLocFn) g_getLocFn = R::FindFunction(g_actorClass, P::name::GetActorLocationFn);
        if (!g_setLocFn) g_setLocFn = R::FindFunction(g_actorClass, P::name::SetActorLocationFn);
        if (!g_getFwdFn) g_getFwdFn = R::FindFunction(g_actorClass, P::name::GetActorForwardVectorFn);
        if (!g_getUpFn) g_getUpFn = R::FindFunction(g_actorClass, P::name::GetActorUpVectorFn);
        if (!g_getRotFn) g_getRotFn = R::FindFunction(g_actorClass, P::name::GetActorRotationFn);
        if (!g_getVelFn) g_getVelFn = R::FindFunction(g_actorClass, P::name::GetActorVelocityFn);
        if (!g_setRotFn) g_setRotFn = R::FindFunction(g_actorClass, P::name::SetActorRotationFn);
        if (!g_setLocRotFn) g_setLocRotFn = R::FindFunction(g_actorClass, P::name::SetActorLocationAndRotationFn);
        if (!g_setTickFn) g_setTickFn = R::FindFunction(g_actorClass, P::name::SetActorTickEnabledFn);
        if (!g_isTickFn) g_isTickFn = R::FindFunction(g_actorClass, P::name::IsActorTickEnabledFn);
        if (!g_getScaleFn) g_getScaleFn = R::FindFunction(g_actorClass, P::name::GetActorScale3DFn);
        if (!g_setScaleFn) g_setScaleFn = R::FindFunction(g_actorClass, P::name::SetActorScale3DFn);
        if (!g_setLifeFn) g_setLifeFn = R::FindFunction(g_actorClass, P::name::SetLifeSpanFn);
        if (!g_setHiddenFn) g_setHiddenFn = R::FindFunction(g_actorClass, P::name::SetActorHiddenInGameFn);
        if (!g_setCollisionFn) g_setCollisionFn = R::FindFunction(g_actorClass, P::name::SetActorEnableCollisionFn);
    }
    return g_actorClass && g_getLocFn && g_setLocFn;
}

}  // namespace

bool TryGetActorLocation(void* actor, FVector& out) {
    // A default vector is the world origin, an ordinary position: a read that could not report its
    // failure would place the actor there, and anything near the origin would measure as adjacent
    // to it. So the read reports failure, and there is no unchecked form.
    out = FVector{};
    if (!actor || !ResolveActorFns()) return false;
    ParamFrame f(g_getLocFn);
    if (!Call(actor, f)) return false;
    if (!f.GetRaw(L"ReturnValue", &out, static_cast<int32_t>(sizeof(out)))) { out = FVector{}; return false; }
    return true;
}

bool TryWasRecentlyRendered(void* actor, float toleranceSeconds, bool& out) {
    out = false;
    void* const fn = actor ? R::FindDispatchFunctionCached(R::ClassOf(actor), L"WasRecentlyRendered") : nullptr;
    ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<float>(L"Tolerance", toleranceSeconds) || !Call(actor, f)) return false;
    out = f.Get<bool>(L"ReturnValue");
    return true;
}

FVector GetActorScale3D(void* actor) {
    // Unit scale on failure: callers stamp it straight into a spawn transform, where a zero scale
    // would collapse the mirror invisibly.
    FVector scl{1.f, 1.f, 1.f};
    if (!actor || !ResolveActorFns() || !g_getScaleFn) return scl;
    ParamFrame f(g_getScaleFn);
    if (!Call(actor, f)) return scl;
    f.GetRaw(L"ReturnValue", &scl, sizeof(scl));
    return scl;
}

bool IsChildActor(void* actor, bool& readable) {
    // See engine.h. Offset states: -2 not yet resolved (retry while the Actor class loads), -1
    // property missing (layout drift; the exclusion goes inert, loudly, once).
    readable = false;
    if (!actor) return false;
    static std::atomic<int32_t> sOff{-2};
    int32_t off = sOff.load(std::memory_order_acquire);
    if (off == -2) {
        void* cls = R::FindClass(P::name::ActorClassName);
        if (cls) {
            off = R::FindPropertyOffset(cls, L"ParentComponent");
            if (off < 0) {
                off = -1;
                UE_LOGW("engine: Actor.ParentComponent not found (engine layout drift?) -- "
                        "child-actor exclusion INERT");
            }
            sOff.store(off, std::memory_order_release);
        } else {
            return false;  // class not loaded yet; retry next call
        }
    }
    if (off < 0) return false;
    struct { int32_t idx; int32_t serial; } weak{};
    std::memcpy(&weak, reinterpret_cast<uint8_t*>(actor) + off, sizeof(weak));
    readable = true;
    return weak.idx >= 0 && weak.serial != 0;
}

bool IsChildActor(void* actor) {
    bool readable = false;
    return IsChildActor(actor, readable);
}

void* ParentActorOf(void* actor, std::wstring* outComponentName) {
    if (outComponentName) outComponentName->clear();
    if (!actor) return nullptr;
    // The offset is cached, as IsChildActor caches it: the property lookup renders every
    // property's name to a string and compares it, climbing the superstruct chain, so an uncached
    // form is a full property walk per child actor per pass, and the portable-identity scan
    // calls this per instance. The same three offset states as IsChildActor.
    static std::atomic<int32_t> sOff{-2};
    int32_t off = sOff.load(std::memory_order_acquire);
    if (off == -2) {
        void* cls = R::FindClass(P::name::ActorClassName);
        if (!cls) return nullptr;                       // class not loaded yet; retry next call
        off = R::FindPropertyOffset(cls, L"ParentComponent");
        if (off < 0) {
            off = -1;
            UE_LOGW("engine: Actor.ParentComponent not found (engine layout drift?) -- the "
                    "child-actor PARENT LINK is inert; portable identities that need it "
                    "will report none");
        }
        sOff.store(off, std::memory_order_release);
    }
    if (off < 0) return nullptr;
    struct { int32_t idx; int32_t serial; } weak{};
    std::memcpy(&weak, reinterpret_cast<uint8_t*>(actor) + off, sizeof(weak));
    void* comp = R::ResolveWeakObject(weak.idx, weak.serial);
    if (!comp) return nullptr;
    if (outComponentName) *outComponentName = R::ToString(R::NameOf(comp));
    return R::OuterOf(comp);   // a UActorComponent's Outer IS its owning AActor
}

bool ForceGarbageCollection() {
    // The engine's collect-garbage call schedules a full purge at the end of the current frame,
    // the engine's own post-level-transition pattern. The adoption sweep destroys around a
    // thousand actors at snapshot complete after a large spawn bracket, and the engine's default
    // purge cadence of about a minute held that pending-kill garbage at a multi-gigabyte client
    // plateau until the periodic purge freed it; pairing the mass destruction with a purge
    // collapses the plateau to seconds. Game thread only.
    static void* sCdo = nullptr;
    static void* sFn = nullptr;
    if (!sCdo) sCdo = R::FindClassDefaultObject(P::name::KismetSystemLibraryClass);
    if (sCdo && !sFn) {
        if (void* cls = R::ClassOf(sCdo)) {
            sFn = R::FindFunction(cls, P::name::CollectGarbageFn);
        }
    }
    if (!sCdo || !sFn) return false;
    ParamFrame f(sFn);
    return Call(sCdo, f);
}



float GetActorCharacterHalfHeight(void* mainPlayerPawn) {
    if (!mainPlayerPawn) return 0.f;
    void* capsule = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(mainPlayerPawn) + P::off::ACharacter_CapsuleComponent);
    if (!capsule) return 0.f;
    return *reinterpret_cast<float*>(
        reinterpret_cast<uint8_t*>(capsule) + P::off::UCapsuleComponent_CapsuleHalfHeight);
}

float GetActorCharacterRadius(void* mainPlayerPawn) {
    if (!mainPlayerPawn) return 0.f;
    void* capsule = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(mainPlayerPawn) + P::off::ACharacter_CapsuleComponent);
    if (!capsule) return 0.f;
    return *reinterpret_cast<float*>(
        reinterpret_cast<uint8_t*>(capsule) + P::off::UCapsuleComponent_CapsuleRadius);
}


FVector GetActorForwardVector(void* actor) {
    FVector fwd;
    if (!actor || !ResolveActorFns() || !g_getFwdFn) return fwd;
    ParamFrame f(g_getFwdFn);
    if (!Call(actor, f)) return fwd;
    f.GetRaw(L"ReturnValue", &fwd, sizeof(fwd));
    return fwd;
}

FVector GetActorUpVector(void* actor) {
    FVector up;
    if (!actor || !ResolveActorFns() || !g_getUpFn) return up;
    ParamFrame f(g_getUpFn);
    if (!Call(actor, f)) return up;
    f.GetRaw(L"ReturnValue", &up, sizeof(up));
    return up;
}

bool TryGetActorRotation(void* actor, FRotator& out) {
    // A zero rotator is an ordinary facing: a read that could not report its failure would turn the
    // actor that way, so the read reports failure.
    out = FRotator{};
    if (!actor || !ResolveActorFns() || !g_getRotFn) return false;
    ParamFrame f(g_getRotFn);
    if (!Call(actor, f)) return false;
    if (!f.GetRaw(L"ReturnValue", &out, static_cast<int32_t>(sizeof(out)))) { out = FRotator{}; return false; }
    return true;
}

FVector GetActorVelocity(void* actor) {
    FVector vel;
    if (!actor || !ResolveActorFns() || !g_getVelFn) return vel;
    ParamFrame f(g_getVelFn);
    if (!Call(actor, f)) return vel;
    f.GetRaw(L"ReturnValue", &vel, sizeof(vel));
    return vel;
}

bool SetActorLocation(void* actor, const FVector& location) {
    if (!actor || !ResolveActorFns()) return false;
    ParamFrame f(g_setLocFn);
    f.SetRaw(L"NewLocation", &location, sizeof(location));
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);  // snap to the absolute pose (no sweep)
    if (!Call(actor, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

bool SetActorRotation(void* actor, const FRotator& rotation) {
    if (!actor || !ResolveActorFns() || !g_setRotFn) {
        UE_LOGE("engine: SetActorRotation unresolved (fn=%p)", g_setRotFn);
        return false;
    }
    ParamFrame f(g_setRotFn);
    f.SetRaw(L"NewRotation", &rotation, sizeof(rotation));
    f.Set<bool>(L"bTeleportPhysics", true);
    if (!Call(actor, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

bool SetActorLocationAndRotation(void* actor, const FVector& location, const FRotator& rotation) {
    if (!actor || !ResolveActorFns() || !g_setLocRotFn) {
        UE_LOGE("engine: SetActorLocationAndRotation unresolved (fn=%p)", g_setLocRotFn);
        return false;
    }
    ParamFrame f(g_setLocRotFn);
    f.SetRaw(L"NewLocation", &location, sizeof(location));
    f.SetRaw(L"NewRotation", &rotation, sizeof(rotation));
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);
    if (!Call(actor, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

bool SetActorScale3D(void* actor, const FVector& scale) {
    if (!actor || !ResolveActorFns() || !g_setScaleFn) {
        UE_LOGE("engine: SetActorScale3D unresolved (fn=%p)", g_setScaleFn);
        return false;
    }
    // SetActorScale3D returns void; success is the success of the ProcessEvent call.
    ParamFrame f(g_setScaleFn);
    f.SetRaw(L"NewScale3D", &scale, sizeof(scale));
    return Call(actor, f);
}

bool SetActorLifeSpan(void* actor, float seconds) {
    if (!actor || !ResolveActorFns() || !g_setLifeFn) return false;
    ParamFrame f(g_setLifeFn);
    return f.Set<float>(L"InLifespan", seconds) && Call(actor, f);
}

float ActorLifeSpanLeft(void* actor) {
    void* const fn = actor ? R::FindDispatchFunctionCached(R::ClassOf(actor), L"GetLifeSpan") : nullptr;
    if (!fn) return 0.f;
    ParamFrame f(fn);
    return f.valid() && Call(actor, f) ? f.Get<float>(L"ReturnValue") : 0.f;
}

bool TryGetComponentWorldRotation(void* component, FRotator& out) {
    if (!component || !R::IsLive(component)) return false;
    static void* fn = nullptr;
    if (!fn) {
        if (void* sc = R::FindClass(P::name::SceneComponentClass))
            fn = R::FindFunction(sc, P::name::GetComponentRotationFn);
    }
    if (!fn) return false;
    ParamFrame f(fn);
    if (!Call(component, f)) return false;
    return f.GetRaw(L"ReturnValue", &out, sizeof(out));
}

FRotator GetComponentWorldRotation(void* component) {
    FRotator rot;
    if (!TryGetComponentWorldRotation(component, rot)) return FRotator{};
    return rot;
}

bool SetComponentWorldRotation(void* component, const FRotator& rotation) {
    if (!component || !R::IsLive(component)) return false;
    static void* fn = nullptr;
    if (!fn) {
        if (void* sc = R::FindClass(P::name::SceneComponentClass))
            fn = R::FindFunction(sc, P::name::SetWorldRotationFn);
    }
    if (!fn) return false;
    ParamFrame f(fn);
    f.SetRaw(L"NewRotation", &rotation, sizeof(rotation));
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);  // K2_SetWorldRotation's FHitResult& out-param frame space is allocated by ParamFrame
    return Call(component, f);
}

bool ProjectWorldToScreen(void* playerController, const FVector& world,
                          FVector2D& outScreen, bool viewportRelative) {
    if (!playerController || !R::IsLive(playerController)) return false;
    static void* fn = nullptr;
    if (!fn) {
        // ProjectWorldLocationToScreen is defined on the player controller base; the local player's
        // controller is a game subclass that inherits it, so the UFunction is resolved off the
        // engine base once and dispatched on the real controller.
        if (void* pc = R::FindClass(P::name::PlayerControllerClassName))
            fn = R::FindFunction(pc, P::name::ProjectWorldToScreenFn);
    }
    if (!fn) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            UE_LOGW("engine: ProjectWorldToScreen unresolved -- PlayerController / "
                    "ProjectWorldLocationToScreen not found; nameplates won't project");
        }
        return false;
    }
    ParamFrame f(fn);
    f.SetRaw(L"WorldLocation", &world, sizeof(world));
    f.Set<bool>(L"bPlayerViewportRelative", viewportRelative);
    if (!Call(playerController, f)) return false;
    f.GetRaw(L"ScreenLocation", &outScreen, sizeof(outScreen));
    return f.Get<bool>(L"ReturnValue");
}

bool SetActorTickEnabled(void* actor, bool enabled) {
    if (!actor || !ResolveActorFns() || !g_setTickFn) {
        UE_LOGE("engine: SetActorTickEnabled unresolved (fn=%p)", g_setTickFn);
        return false;
    }
    ParamFrame f(g_setTickFn);
    f.Set<bool>(L"bEnabled", enabled);
    return Call(actor, f);
}

bool IsActorTickEnabled(void* actor) {
    if (!actor || !ResolveActorFns() || !g_isTickFn) return false;
    ParamFrame f(g_isTickFn);
    if (!Call(actor, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}

bool SetActorHiddenInGame(void* actor, bool hidden) {
    // Visual only: hidden is a separate flag from collision. The deferred-mirror layer hides a
    // mirror until reconcile resolves, then reveals it. Game thread.
    if (!actor || !ResolveActorFns() || !g_setHiddenFn) {
        UE_LOGE("engine: SetActorHiddenInGame unresolved (fn=%p)", g_setHiddenFn);
        return false;
    }
    ParamFrame f(g_setHiddenFn);
    f.Set<bool>(L"bNewHidden", hidden);
    return Call(actor, f);
}

bool SetActorEnableCollision(void* actor, bool enabled) {
    // The whole actor's collision flag: mirror_defer's Off mode takes it for a hidden mirror that must be
    // neither grab-trace-hittable nor physics-active; a hide alone leaves collision on. Game thread.
    if (!actor || !ResolveActorFns() || !g_setCollisionFn) {
        UE_LOGE("engine: SetActorEnableCollision unresolved (fn=%p)", g_setCollisionFn);
        return false;
    }
    ParamFrame f(g_setCollisionFn);
    f.Set<bool>(L"bNewActorEnableCollision", enabled);
    return Call(actor, f);
}

namespace {
// CustomTimeDilation's offset per actor class, found or (-1) not: a class asked again is not searched
// again and its warning is said once. A handful of classes ask (the player's body, the effect classes).
struct TimeDilationOffset { void* cls; int32_t off; };
std::vector<TimeDilationOffset> g_timeDilationOffsets;
}  // namespace

bool SetCustomTimeDilation(void* actor, float value) {
    UE_ASSERT_GAME_THREAD("engine::SetCustomTimeDilation");
    if (!actor || !std::isfinite(value)) return false;
    void* const cls = R::ClassOf(actor);
    if (!cls) return false;
    int32_t off = -2;
    for (const TimeDilationOffset& e : g_timeDilationOffsets)
        if (e.cls == cls) { off = e.off; break; }
    if (off == -2) {
        off = R::FindPropertyOffset(cls, L"CustomTimeDilation");
        g_timeDilationOffsets.push_back({cls, off});
        if (off < 0)
            UE_LOGW("engine: CustomTimeDilation did not resolve on %ls", R::ToString(R::NameOf(cls)).c_str());
    }
    if (off < 0) return false;
    *reinterpret_cast<float*>(static_cast<uint8_t*>(actor) + off) = value;
    return true;
}



namespace { void* g_teleportToFn = nullptr; void* g_getActorBoundsFn = nullptr; }

bool GetActorBounds(void* actor, bool onlyColliding, FVector& outOrigin, FVector& outBoxExtent) {
    if (!actor || !ResolveActorFns()) return false;
    if (!g_getActorBoundsFn) g_getActorBoundsFn = R::FindFunction(g_actorClass, P::name::GetActorBoundsFn);
    if (!g_getActorBoundsFn) { UE_LOGE("engine: GetActorBounds unresolved"); return false; }
    ParamFrame f(g_getActorBoundsFn);
    f.Set<bool>(L"bOnlyCollidingComponents", onlyColliding);
    f.Set<bool>(L"bIncludeFromChildActors", false);
    if (!Call(actor, f)) return false;
    f.GetRaw(L"Origin", &outOrigin, sizeof(outOrigin));
    f.GetRaw(L"BoxExtent", &outBoxExtent, sizeof(outBoxExtent));
    return true;
}

// The target ORIGIN is not its surface, and the game traces stop at whatever they HIT, so a large
// prop is legitimately reachable from further away than reach-from-origin. Measure the real bounds
// instead of inventing a constant fudge for "big things".
//
// `GetActorBounds` returning true means THE DISPATCH SUCCEEDED, not that the box is meaningful:
// UE4's `AActor::GetActorBounds` starts from an empty FBox and expands it per qualifying
// component, so an actor with no COLLIDING components (carried, physics off, inside a container)
// yields Origin=(0,0,0) Extent=(0,0,0) -- the WORLD ORIGIN, an ordinary position. A zero extent is
// therefore "no bounds", never "a point-sized prop at the origin".
bool ActorReachSphere(void* actor, FVector& outCenter, float& outRadiusUU) {
    outRadiusUU = 0.f;
    FVector extent{};
    const bool haveBounds = GetActorBounds(actor, /*onlyColliding=*/true, outCenter, extent) &&
                            !(extent.X == 0.f && extent.Y == 0.f && extent.Z == 0.f);
    if (haveBounds) {
        outRadiusUU = std::sqrt(extent.X * extent.X + extent.Y * extent.Y + extent.Z * extent.Z);
        return true;
    }
    // A failed read answers false: a target placed at the world origin would authorize anything
    // else near it -- a fail-OPEN inside a function whose job is to fail closed.
    return TryGetActorLocation(actor, outCenter);
}

bool TeleportTo(void* actor, const FVector& location, const FRotator& rotation) {
    if (!actor || !ResolveActorFns()) return false;
    if (!g_teleportToFn) g_teleportToFn = R::FindFunction(g_actorClass, P::name::TeleportToFn);
    if (!g_teleportToFn) { UE_LOGE("engine: TeleportTo unresolved"); return false; }
    ParamFrame f(g_teleportToFn);
    f.SetRaw(L"DestLocation", &location, sizeof(location));
    f.SetRaw(L"DestRotation", &rotation, sizeof(rotation));
    if (!Call(actor, f)) return false;
    return f.Get<bool>(L"ReturnValue");
}



void WriteObjectField(void* target, size_t byteOffset, void* value) {
    if (!target) return;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(target) + byteOffset) = value;
}

void LogClassProperties(const wchar_t* className) {
    void* cls = R::FindClass(className);
    if (!cls) {
        UE_LOGW("LogClassProperties: class '%ls' not found", className);
        return;
    }
    UE_LOGI("LogClassProperties: %ls FProperty chain (own props only, no super):", className);
    auto* field = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(cls) +
                                               P::off::UStruct_ChildProperties);
    int idx = 0;
    while (field) {
        const auto name = R::ToString(*reinterpret_cast<const R::FName*>(field + P::off::FField_NamePrivate));
        const int32_t off = *reinterpret_cast<int32_t*>(field + P::off::FProperty_Offset_Internal);
        const int32_t sz = *reinterpret_cast<int32_t*>(field + P::off::FProperty_ElementSize) *
                           *reinterpret_cast<int32_t*>(field + P::off::FProperty_ArrayDim);
        UE_LOGI("  [%d] %ls @ +0x%X size=%d", idx, name.c_str(), off, sz);
        ++idx;
        field = *reinterpret_cast<uint8_t**>(field + P::off::FField_Next);
    }
    UE_LOGI("LogClassProperties: %ls -- %d properties listed", className, idx);
}

void* GetWorldContext() {
    // The GameInstance outlives every level; before it is up, the world. Both are held by the world
    // singleton, revalidated by slot, serial and world, so a World a level reload freed is never
    // handed out -- a stale one once made every deferred spawn return null.
    if (void* gi = world_singleton::GameInstance()) return gi;
    return world_singleton::Find(P::name::WorldClass);
}

// SpawnSoundAttenuation and PlaySoundAtLocation live in ue_wrap/engine/engine_audio.cpp; the
// declarations remain in engine.h.

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.f;

// The turn made by `second` and then by `first`, each {x, y, z, w}.
void ComposeTurns(const float first[4], const float second[4], float out[4]) {
    const FVector u{first[0], first[1], first[2]}, v{second[0], second[1], second[2]};
    const float s = first[3], t = second[3];
    out[0] = s * v.X + t * u.X + (u.Y * v.Z - u.Z * v.Y);
    out[1] = s * v.Y + t * u.Y + (u.Z * v.X - u.X * v.Z);
    out[2] = s * v.Z + t * u.Z + (u.X * v.Y - u.Y * v.X);
    out[3] = s * t - (u.X * v.X + u.Y * v.Y + u.Z * v.Z);
}

float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

}  // namespace

void RotatorToQuat(float pitchDeg, float yawDeg, float rollDeg,
                   float& qx, float& qy, float& qz, float& qw) {
    const float yaw = yawDeg * kDegToRad / 2.f, pitch = pitchDeg * kDegToRad / 2.f, roll = rollDeg * kDegToRad / 2.f;
    const float aboutUp[4]      = {0.f, 0.f, std::sin(yaw), std::cos(yaw)};
    const float aboutRight[4]   = {0.f, -std::sin(pitch), 0.f, std::cos(pitch)};
    const float aboutForward[4] = {-std::sin(roll), 0.f, 0.f, std::cos(roll)};
    float headed[4], q[4];
    ComposeTurns(aboutUp, aboutRight, headed);
    ComposeTurns(headed, aboutForward, q);
    qx = q[0]; qy = q[1]; qz = q[2]; qw = q[3];
}

FRotator QuatToRotator(float x, float y, float z, float w) {
    // Where the turn takes the forward and the right axis.
    const float forward[3] = {1.f - 2.f * (y * y + z * z), 2.f * (x * y + w * z), 2.f * (x * z - w * y)};
    const float right[3]   = {2.f * (x * y - w * z), 1.f - 2.f * (x * x + z * z), 2.f * (y * z + w * x)};
    const float pitch = std::atan2(forward[2], std::sqrt(forward[0] * forward[0] + forward[1] * forward[1]));
    const float yaw   = std::atan2(forward[1], forward[0]);
    // The roll is read against the right axis of the same heading with no roll, so straight up and down, where the
    // heading is any, the two still make up the one orientation.
    const float level[3] = {-std::sin(yaw), std::cos(yaw), 0.f};
    const float above[3] = {-forward[2] * level[1], forward[2] * level[0],
                            forward[0] * level[1] - forward[1] * level[0]};
    FRotator r;
    r.Pitch = pitch / kDegToRad;
    r.Yaw   = yaw / kDegToRad;
    r.Roll  = std::atan2(-Dot(right, above), Dot(right, level)) / kDegToRad;
    return r;
}

void QuatBlend(const float a[4], const float b[4], float t, float out[4]) {
    float apart = 0.f, together = 0.f;  // b and -b are one orientation: the nearer of the two is mixed in
    for (int i = 0; i < 4; ++i) {
        apart    += (a[i] - b[i]) * (a[i] - b[i]);
        together += (a[i] + b[i]) * (a[i] + b[i]);
    }
    const float toB = apart <= together ? t : -t;
    float lengthSq = 0.f;
    for (int i = 0; i < 4; ++i) {
        out[i] = a[i] * (1.f - t) + b[i] * toB;
        lengthSq += out[i] * out[i];
    }
    const float length = std::sqrt(lengthSq);  // never 0: the nearer of b and -b is at most a right angle away in 4D
    for (int i = 0; i < 4; ++i) out[i] /= length;
}

float RotatorAngleDeg(const FRotator& a, const FRotator& b) {
    float p[4], q[4];
    RotatorToQuat(a.Pitch, a.Yaw, a.Roll, p[0], p[1], p[2], p[3]);
    RotatorToQuat(b.Pitch, b.Yaw, b.Roll, q[0], q[1], q[2], q[3]);
    double dot = 0.0, np = 0.0, nq = 0.0;
    for (int i = 0; i < 4; ++i) {
        dot += static_cast<double>(p[i]) * q[i];
        np += static_cast<double>(p[i]) * p[i];
        nq += static_cast<double>(q[i]) * q[i];
    }
    const double c = std::fabs(dot) / std::sqrt(np * nq);
    return static_cast<float>(2.0 * std::acos(c > 1.0 ? 1.0 : c) * (180.0 / 3.14159265358979323846));
}

}  // namespace ue_wrap::engine
