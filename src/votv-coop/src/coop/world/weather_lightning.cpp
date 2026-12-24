// coop/world/weather_lightning.cpp -- see coop/world/weather_lightning.h.

#include "coop/world/weather_lightning.h"

#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>

namespace coop::weather_lightning {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;

// Atomic session pointer -- the POST observer is registered once but fires for the session
// lifetime; on Stop/Start the harness re-stores the new pointer via SetSession so the observer's
// role/connected checks read the current session. Acquire/release matches weather_sync's g_session
// pattern.
std::atomic<coop::net::Session*> g_session{nullptr};

UE_FACT_FN(kRowBeginDeferredSpawn, "weather_lightning", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass",
           Declared);

// Resolved-once dependencies, kept for the process: the GameplayStatics parts are native, and
// lightningStrike_C is an import of mainPlayer_C, which is one class object in every world.
void* g_gameplayStaticsCdo   = nullptr;
ue_wrap::facts::Resolved g_beginDeferredSpawn;  // the row's function, handed to the observer registration
void* g_beginDeferredSpawnFn = nullptr;
void* g_finishSpawnFn        = nullptr;
void* g_lightningStrikeClass = nullptr;
int32_t g_spawnActorClassParamOff = -1;
int32_t g_spawnTransformParamOff  = -1;
bool g_observerRegistered = false;
bool g_observerRefused = false;  // the observer table was full this session: a capacity fault, said once
bool g_spawnPathRefused = false; // GameplayStatics lacks a part of the spawn path: a fact of the build

// HOST POST observer on BeginDeferredActorSpawnFromClass. Fires for EVERY deferred spawn (it also
// carries NPC and prop spawns); filtered by ActorClass == lightningStrike_C. The strike's actor
// location IS the SpawnTransform translation.
void OnSpawnPostLightning(void* /*self*/, void* /*function*/, void* params) {
    if (!params) return;
    if (g_spawnActorClassParamOff < 0 || g_spawnTransformParamOff < 0) return;
    if (!g_lightningStrikeClass) return;

    // ActorClass filter -- exact pointer match; lightningStrike_C has no subclasses in VOTV. A
    // pointer compare, not a string walk, so this is safe to run on every spawn.
    void* actorClass = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(params) + g_spawnActorClassParamOff);
    if (actorClass != g_lightningStrikeClass) return;

    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    if (s->role() != coop::net::Role::Host) return;  // host-only sender

    // Read SpawnTransform.Translation (16-byte FQuat first, then 12-byte
    // FVector translation -- same layout as npc_sync uses).
    const uint8_t* xform = reinterpret_cast<const uint8_t*>(params) + g_spawnTransformParamOff;
    coop::net::LightningStrikePayload p{};
    // The host stamps its own local Player Element id.
    {
        const coop::element::ElementId selfEid =
            coop::players::Registry::Get().LocalPlayerElementId();
        p.senderElementId =
            (selfEid == coop::element::kInvalidId) ? 0u : selfEid;
    }
    p.locX = *reinterpret_cast<const float*>(xform + 0x10);
    p.locY = *reinterpret_cast<const float*>(xform + 0x14);
    p.locZ = *reinterpret_cast<const float*>(xform + 0x18);

    const bool sent = s->SendReliable(
        coop::net::ReliableKind::LightningStrike, &p, sizeof(p));
    if (!sent) {
        UE_LOGW("weather: lightning SendReliable failed (channel busy) -- "
                "strike at (%.0f, %.0f, %.0f) NOT broadcast", p.locX, p.locY, p.locZ);
        return;
    }
    UE_LOGI("weather: host broadcast LightningStrike at (%.0f, %.0f, %.0f)",
            p.locX, p.locY, p.locZ);
}

}  // namespace

void SetSession(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

bool TryResolve() {
    if (g_spawnPathRefused) return false;
    // The spawn path is the engine's own GameplayStatics, there from boot: resolved once, and a part
    // of it that does not resolve is a fact of this engine build, said once and not asked again (the
    // default object's lookup walks the object array).
    if (!g_beginDeferredSpawnFn || !g_finishSpawnFn || g_spawnActorClassParamOff < 0 ||
        g_spawnTransformParamOff < 0) {
        g_gameplayStaticsCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
        void* gsCls = g_gameplayStaticsCdo ? R::ClassOf(g_gameplayStaticsCdo) : nullptr;
        g_beginDeferredSpawn = ue_wrap::facts::Resolve(kRowBeginDeferredSpawn);
        g_beginDeferredSpawnFn = g_beginDeferredSpawn.Fn();
        g_finishSpawnFn = gsCls ? R::FindFunction(gsCls, P::name::FinishSpawningActorFn) : nullptr;
        g_spawnActorClassParamOff =
            g_beginDeferredSpawnFn ? R::FindParamOffset(g_beginDeferredSpawnFn, L"ActorClass") : -1;
        g_spawnTransformParamOff =
            g_beginDeferredSpawnFn ? R::FindParamOffset(g_beginDeferredSpawnFn, L"SpawnTransform") : -1;
        if (!g_finishSpawnFn || g_spawnActorClassParamOff < 0 || g_spawnTransformParamOff < 0) {
            g_spawnPathRefused = true;
            UE_LOGE("weather: lightning spawn path unresolved on GameplayStatics (cdo=%p begin=%p finish=%p "
                    "ActorClass@%d SpawnTransform@%d) -- no strike is observed or spawned this process",
                    g_gameplayStaticsCdo, g_beginDeferredSpawnFn, g_finishSpawnFn, g_spawnActorClassParamOff,
                    g_spawnTransformParamOff);
            return false;
        }
    }

    // One index lookup, a miss included, so a caller may ask on every use until the class loads.
    if (!g_lightningStrikeClass) {
        g_lightningStrikeClass = ue_wrap::object_index::ClassByName(P::name::LightningStrikeClass);
    }
    if (!g_lightningStrikeClass) return false;

    return true;
}

bool RegisterHostObserver() {
    if (g_observerRegistered || g_observerRefused) return true;
    if (!TryResolve()) return false;
    if (!GT::RegisterPostObserver(g_beginDeferredSpawn, &OnSpawnPostLightning)) {
        g_observerRefused = true;
        UE_LOGE("weather: lightning POST observer registration FAILED "
                "(observer table full? bump kMaxObservers) -- no strike is sent this session");
        return true;
    }
    g_observerRegistered = true;
    UE_LOGI("weather: HOST lightning POST observer registered on %ls @ %p "
            "(ActorClass@%d, SpawnTransform@%d, lightningStrike_C=%p)",
            P::name::BeginDeferredSpawnFn, g_beginDeferredSpawnFn,
            g_spawnActorClassParamOff, g_spawnTransformParamOff,
            g_lightningStrikeClass);
    return true;
}

void OnDisconnect() {
    if (g_observerRegistered && g_beginDeferredSpawnFn) {
        GT::UnregisterObservers(g_beginDeferredSpawnFn, &OnSpawnPostLightning);
        g_observerRegistered = false;
        UE_LOGI("weather: lightning OnDisconnect unregistered POST observer");
    }
    g_observerRefused = false;
    // Clear cached session pointer so a stale Session* can't leak into the
    // next session's observer fires before SetSession is re-called.
    g_session.store(nullptr, std::memory_order_release);
}

void Apply(const coop::net::LightningStrikePayload& payload) {
    if (!GT::IsGameThread()) {
        UE_LOGW("weather: lightning Apply off-game-thread -- dropping");
        return;
    }
    // The "is sender host?" trust-bound check is the world event dispatcher's: it validates
    // senderPeerSlot == 0 before posting here.
    if (!TryResolve()) {
        UE_LOGW("weather: lightning Apply spawn path not resolved "
                "(cdo=%p begin=%p finish=%p cls=%p) -- dropping",
                g_gameplayStaticsCdo, g_beginDeferredSpawnFn, g_finishSpawnFn,
                g_lightningStrikeClass);
        return;
    }

    // Build FTransform at the received location. FTransform layout:
    //   FQuat Rotation (16 B, XYZW; the identity's W is the 0x0C write below)
    //   FVector Translation @ 0x10 (12 B)
    //   FVector Scale3D @ 0x20 (12 B; identity = (1,1,1))
    // Strike orientation is not meaningful -- the bolt is vertical -- so the rotation is left
    // identity.
    alignas(16) uint8_t xform[48] = {};
    *reinterpret_cast<float*>(xform + 0x0C) = 1.f;   // FQuat.W = 1 (identity)
    *reinterpret_cast<float*>(xform + 0x10) = payload.locX;
    *reinterpret_cast<float*>(xform + 0x14) = payload.locY;
    *reinterpret_cast<float*>(xform + 0x18) = payload.locZ;
    *reinterpret_cast<float*>(xform + 0x20) = 1.f;   // Scale.X
    *reinterpret_cast<float*>(xform + 0x24) = 1.f;   // Scale.Y
    *reinterpret_cast<float*>(xform + 0x28) = 1.f;   // Scale.Z

    ue_wrap::ParamFrame f(g_beginDeferredSpawnFn);
    f.Set<void*>(L"WorldContextObject", coop::players::Registry::Get().Local());
    f.Set<void*>(L"ActorClass", g_lightningStrikeClass);
    f.SetRaw(L"SpawnTransform", xform, sizeof(xform));
    // CollisionHandlingOverride = 1 (AlwaysSpawn). UE4's enum: 0 = Undefined delegates to the class
    // default, which may be collision-conditional and would silently drop a strike landing on a
    // geometry edge; 2-4 are the conditional modes. The host already spawned at this location, so
    // the client always materialises it.
    f.Set<uint8_t>(L"CollisionHandlingOverride", 1);
    ue_wrap::Call(g_gameplayStaticsCdo, f);
    void* actor = f.Get<void*>(L"ReturnValue");
    if (!actor) {
        UE_LOGW("weather: lightning Apply BeginDeferred returned null "
                "for loc=(%.0f, %.0f, %.0f) -- skipping",
                payload.locX, payload.locY, payload.locZ);
        return;
    }
    // FinishSpawningActor(Actor, SpawnTransform).
    ue_wrap::ParamFrame f2(g_finishSpawnFn);
    f2.Set<void*>(L"Actor", actor);
    f2.SetRaw(L"SpawnTransform", xform, sizeof(xform));
    ue_wrap::Call(g_gameplayStaticsCdo, f2);
    UE_LOGI("weather: lightning Apply spawned lightningStrike_C=%p at "
            "(%.0f, %.0f, %.0f)", actor, payload.locX, payload.locY, payload.locZ);
}

}  // namespace coop::weather_lightning
