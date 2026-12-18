// ue_wrap/engine/engine_spawn.cpp -- spawning and destroying actors.
//
// Public API lives in ue_wrap/engine/engine.h. Spawn and destroy stand together because one rule covers both:
// neither runs inside the object-index drain (a ready or listener posts its spawn or destroy instead), and the
// UE_ASSERT at the top of each entry point is that rule.

#include "ue_wrap/engine/engine.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cmath>
#include <cstdint>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

void* g_gsCdo = nullptr;       // Default__GameplayStatics
void* g_beginSpawnFn = nullptr;
void* g_finishSpawnFn = nullptr;
void* g_destroyActorClass = nullptr;
void* g_destroyActorFn = nullptr;  // AActor::K2_DestroyActor

// Always spawn, whatever the collision: the orphan must exist even if it overlaps geometry.
constexpr uint8_t kAlwaysSpawn = 1;

bool ResolveSpawn() {
    if (!g_gsCdo) g_gsCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    if (g_gsCdo) {
        void* cls = R::ClassOf(g_gsCdo);
        if (cls && !g_beginSpawnFn) g_beginSpawnFn = R::FindFunction(cls, P::name::BeginDeferredSpawnFn);
        if (cls && !g_finishSpawnFn) g_finishSpawnFn = R::FindFunction(cls, P::name::FinishSpawningActorFn);
    }
    return g_gsCdo && g_beginSpawnFn && g_finishSpawnFn;
}

// Build a transform with rotation from an FRotator (degrees to quaternion). UE4 uses Pitch=Y,
// Yaw=Z, Roll=X for the rotator-to-quaternion order.
FTransform MakeTransform(const FVector& location, const FRotator& rotation) {
    FTransform t = MakeTransform(location);
    const float pitch = rotation.Pitch * 0.00872664625f;  // deg -> rad / 2
    const float yaw   = rotation.Yaw   * 0.00872664625f;
    const float roll  = rotation.Roll  * 0.00872664625f;
    const float sp = std::sin(pitch), cp = std::cos(pitch);
    const float sy = std::sin(yaw),   cy = std::cos(yaw);
    const float sr = std::sin(roll),  cr = std::cos(roll);
    t.RotX =  cr * sp * sy - sr * cp * cy;
    t.RotY = -cr * sp * cy - sr * cp * sy;
    t.RotZ =  cr * cp * sy - sr * sp * cy;
    t.RotW =  cr * cp * cy + sr * sp * sy;
    return t;
}

bool ResolveDestroy() {
    if (!g_destroyActorClass) g_destroyActorClass = R::FindClass(P::name::ActorClassName);
    if (g_destroyActorClass && !g_destroyActorFn)
        g_destroyActorFn = R::FindFunction(g_destroyActorClass, P::name::DestroyActorFn);
    if (!g_destroyActorFn) {
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGE("engine: DestroyActor unresolved (actor class=%p) -- no actor is destroyed", g_destroyActorClass);
        }
    }
    return g_destroyActorFn != nullptr;
}

}  // namespace

void* SpawnActor(void* actorClass, const FVector& location, bool inertPawn, BeforeFinishFn beforeFinish,
                 void* ctx) {
    UE_ASSERT_GAME_THREAD("engine::SpawnActor");
    UE_ASSERT(!object_index::InDrain());
    if (!actorClass) return nullptr;
    if (!ResolveSpawn()) {
        UE_LOGE("engine: SpawnActor unresolved (cdo=%p begin=%p finish=%p)",
                g_gsCdo, g_beginSpawnFn, g_finishSpawnFn);
        return nullptr;
    }
    const FTransform xform = MakeTransform(location);

    // Step one: the deferred spawn returns an uninitialised actor.
    ParamFrame begin(g_beginSpawnFn);
    begin.Set<void*>(L"WorldContextObject", GetWorldContext());
    begin.Set<void*>(L"ActorClass", actorClass);
    begin.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
    begin.Set<uint8_t>(L"CollisionHandlingOverride", kAlwaysSpawn);
    begin.Set<void*>(L"Owner", nullptr);
    if (!Call(g_gsCdo, begin)) {
        UE_LOGE("engine: BeginDeferredActorSpawnFromClass call failed");
        return nullptr;
    }
    void* actor = begin.Get<void*>(L"ReturnValue");
    if (!actor) {
        UE_LOGE("engine: BeginDeferredActorSpawnFromClass returned null");
        return nullptr;
    }
    // Read while the actor is known live, so the failed-finish branch below can tell it from a recycled address.
    const int32_t actorIdx = R::InternalIndexOf(actor);

    // Before FinishSpawningActor runs BeginPlay the pawn is made inert: BeginPlay's native auto-possess reads the
    // fields MakePawnInert clears.
    if (inertPawn) {
        const PawnInertResult inert = MakePawnInert(actor);
        if (inert != PawnInertResult::Made)
            UE_LOGE("engine: SpawnActor inertPawn requested for '%ls', which %s -- it is left as spawned",
                    R::ClassNameOf(actor).c_str(),
                    inert == PawnInertResult::Unresolved ? "could not be judged (the Pawn class did not resolve)"
                                                         : "is not a pawn");
    }
    // The caller's last word on the deferred actor: what must hold from its BeginPlay on is set here.
    if (beforeFinish) beforeFinish(ctx, actor);

    // Step two: FinishSpawningActor runs the actor's construction and BeginPlay and returns the
    // same actor.
    ParamFrame finish(g_finishSpawnFn);
    finish.Set<void*>(L"Actor", actor);
    finish.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
    if (!Call(g_gsCdo, finish)) {
        UE_LOGE("engine: FinishSpawningActor call failed");
        // The begun actor is not left in the world, half made: no caller holds it (the result is null), and the
        // engine would keep it. A failed finish call may have faulted past begin-play; if it began play, its
        // destroy is an ordinary end of play to every observer, and if it did not there is none.
        if (R::IsLiveByIndex(actor, actorIdx)) {
            UE_LOGW("engine: SpawnActor: the finish of a '%ls' failed -- the begun actor is destroyed",
                    R::ClassNameOf(actor).c_str());
            DestroyActor(actor);
        }
        return nullptr;
    }
    void* finished = finish.Get<void*>(L"ReturnValue");
    UE_LOGI("engine: SpawnActor -> %p (finished %p) at (%.0f,%.0f,%.0f)",
            actor, finished, location.X, location.Y, location.Z);
    return finished ? finished : actor;
}

void* BeginDeferredSpawn(void* actorClass, const FVector& location, const FRotator& rotation, uint8_t collision,
                         const FVector* scale) {
    UE_ASSERT_GAME_THREAD("engine::BeginDeferredSpawn");
    UE_ASSERT(!object_index::InDrain());
    if (!actorClass) return nullptr;
    if (!ResolveSpawn()) {
        UE_LOGE("engine: BeginDeferredSpawn unresolved (cdo=%p begin=%p)",
                g_gsCdo, g_beginSpawnFn);
        return nullptr;
    }
    FTransform xform = MakeTransform(location, rotation);
    if (scale) { xform.SX = scale->X; xform.SY = scale->Y; xform.SZ = scale->Z; }
    ParamFrame begin(g_beginSpawnFn);
    begin.Set<void*>(L"WorldContextObject", GetWorldContext());
    begin.Set<void*>(L"ActorClass", actorClass);
    begin.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
    begin.Set<uint8_t>(L"CollisionHandlingOverride", collision);
    begin.Set<void*>(L"Owner", nullptr);
    if (!Call(g_gsCdo, begin)) {
        UE_LOGE("engine: BeginDeferredSpawn call failed");
        return nullptr;
    }
    return begin.Get<void*>(L"ReturnValue");
}

bool FinishDeferredSpawn(void* actor, const FVector& location, const FRotator& rotation, const FVector* scale) {
    UE_ASSERT_GAME_THREAD("engine::FinishDeferredSpawn");
    UE_ASSERT(!object_index::InDrain());
    if (!actor || !ResolveSpawn()) return false;
    FTransform xform = MakeTransform(location, rotation);
    if (scale) { xform.SX = scale->X; xform.SY = scale->Y; xform.SZ = scale->Z; }
    ParamFrame finish(g_finishSpawnFn);
    finish.Set<void*>(L"Actor", actor);
    finish.SetRaw(L"SpawnTransform", &xform, sizeof(xform));
    if (!Call(g_gsCdo, finish)) {
        UE_LOGE("engine: FinishDeferredSpawn call failed");
        return false;
    }
    return true;
}

bool DestroyActor(void* actor) {
    UE_ASSERT_GAME_THREAD("engine::DestroyActor");
    UE_ASSERT(!object_index::InDrain());
    if (!actor || !ResolveDestroy()) return false;
    ParamFrame f(g_destroyActorFn);  // K2_DestroyActor: no params
    return Call(actor, f);
}

}  // namespace ue_wrap::engine
