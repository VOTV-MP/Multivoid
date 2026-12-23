// coop/props/host_spawn_watcher.cpp -- see coop/props/host_spawn_watcher.h.

#include "coop/player/level_visit.h"
#include "coop/props/host_spawn_watcher.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"          // EidForActor (drain: tracked/mirror exclusion)
#include "coop/net/prop_spawn_hook.h"   // the drill seam the spawn record rides
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"          // LocalHandActor (drain: hotbar view-actor exclusion)
#include "coop/props/prop_echo_suppress.h"  // IsMirrorSpawn (mirror-spawn exclusion)
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_lifecycle.h"      // ExpressSpawnedProp (reuse the keyed broadcast)
#include "coop/props/prop_save_data.h"      // PublishHostBirth (the record behind the express)
#include "coop/props/container_birth.h"  // NoteHostBirth (a container's contents behind it)
#include "coop/props/prop_drive_host.h"          // Coast (a falling birth's pose until it rests)
#include "coop/props/prop_syncer_host.h"          // ElectFromMark: a thrown birth is its thrower's to sync
#include "coop/props/prop_wire_parity.h"         // PhysFlagsOf (frozen, static and sleep)
#include "coop/props/remote_prop_spawn.h"
#include "coop/session/host_world_settle.h"  // Settled: the host's start-up births are not live edits
#include "coop/shots/shot_rows.h"            // HasShowCopy: a shot actor the watchers are cued to, never expressed
#include "coop/props/join_membership_sweep.h"  // the join claim and sweep
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"  // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/container_inventory.h"  // IsContainer (a tracked container still owes its contents)
#include "ue_wrap/actors/prop.h"            // IsDescendantOfProp (the keyed-prop gate for the Q-menu seam)
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"       // FTransform (the reflected SpawnTransform param layout)
#include "ue_wrap/core/ufunction_hook.h"  // the FinishSpawningActor Func patch, the keyed spawn seam
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>          // asin/atan2 for the FQuat -> FRotator conversion
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace coop::host_spawn_watcher {
namespace {

namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace PT = coop::prop_element_tracker;

UE_FACT_FN(kRowBeginDeferredSpawn, "host_spawn_watcher", L"GameplayStatics",
           L"BeginDeferredActorSpawnFromClass", Declared);
UE_FACT_FN(kRowFinishSpawningActor, "host_spawn_watcher", L"GameplayStatics", L"FinishSpawningActor", Declared);

// The atomic session pointer: the POST observer is registered once but fires for the session
// lifetime, and the harness re-stores the boot-lifetime pointer through the install.
std::atomic<coop::net::Session*> g_session{nullptr};

inline coop::net::Session* LoadSession() {
    return g_session.load(std::memory_order_acquire);
}

// Resolved-once dependencies; object-array entries do not unload in the shipped engine.
ue_wrap::facts::Resolved g_beginDeferredFn;
int32_t g_classParamOff     = -1;   // ActorClass UClass* param
int32_t g_returnParamOff     = -1;   // ReturnValue AActor* param
int32_t g_xformParamOff      = -1;   // the SpawnTransform param, the spawn pose; the actor is not positioned yet at the POST
ue_wrap::facts::Resolved g_finishSpawnFn;  // FinishSpawningActor, the keyed sandbox-menu seam
int32_t g_finishReturnOff    = -1;       // FinishSpawningActor ReturnValue (the finished actor)
bool    g_observerRegistered = false;  // also the permanent give-up latch
bool    g_classesResolved    = false;

// The ambient-prop class set (the pinecone spawner's outputs), resolved from the profile's
// mirror class list. Exact-pointer matched: these are leaf classes with no in-scope
// subclasses, so a hierarchy walk is unnecessary.
void* g_propClasses[ue_wrap::profile::name::kAmbientPropSpawnMirrorClassesSize] = {};

bool IsMirroredPropClass(void* cls) {
    if (!cls) return false;
    for (void* c : g_propClasses) {
        if (c && c == cls) return true;
    }
    return false;
}

// The death-watch for the mirrored transient props. A pinecone self-expires through its
// lifespan (an engine destroy; the spawner-spawned actor has no observable blueprint destroy),
// so each broadcast prop is liveness-checked and a destroy for its eid emitted the tick its
// actor dies. Game thread only, guarded on the producer side by the POST's game-thread gate.
struct WatchedProp {
    void*    actor       = nullptr;
    int32_t  internalIdx = -1;   // captured live -> IsLiveByIndex without deref
    uint32_t eid         = 0;    // PropDestroy identity (key=None)
};
std::vector<WatchedProp> g_watched;
// The cap is a runaway backstop: pinecones spawn on a random multi-second interval and expire
// after minutes, so only a handful are live at once. A shed entry silently loses that prop's
// despawn, hence the warning on overflow.
constexpr size_t kMaxWatched = 256;

void WatchSpawnedProp(void* actor, uint32_t eid) {
    if (!actor || eid == 0 || eid == coop::element::kInvalidId) return;
    const int32_t idx = R::InternalIndexOf(actor);
    if (idx < 0) return;
    for (auto& w : g_watched) {
        if (w.eid == eid) { w.actor = actor; w.internalIdx = idx; return; }
    }
    if (g_watched.size() >= kMaxWatched) {
        UE_LOGW("host_spawn_watcher: watch cap %zu hit -- shedding eid=%u (its despawn is lost)",
                kMaxWatched, g_watched.front().eid);
        g_watched.erase(g_watched.begin());
    }
    g_watched.push_back(WatchedProp{actor, idx, eid});
}

// The owner POST observer on the deferred spawn, peer-symmetric: the ambient set is an owner
// effect, since the pinecone spawner anchors at the local player's camera, so each peer rolls
// its own forest drops and broadcasts them, the firefly authority shape on the prop spawn
// pipeline. It fires for every deferred spawn (NPCs, lightning, every prop), filtered fast by
// an exact class-pointer match against the small ambient set before any actor dereference.
// The game-thread gate: actor spawning is game-thread-only in the engine, so a deferred-spawn
// POST is always on the game thread, the guard never misses a real spawn, and it is safe to
// dispatch UFunctions and mutate the game-thread-only watch list (the NPC POST, by contrast,
// reads only params and tolerates the parallel-animation worker dispatch).
void OnSpawnPost(void* /*self*/, void* /*function*/, void* params) {
    if (!GT::IsGameThread()) return;
    if (!params || g_classParamOff < 0 || g_returnParamOff < 0 || g_xformParamOff < 0) return;

    // Any connected peer broadcasts its own ambient spawns, the owner effect. The mirror-scope
    // check kills the echo: a wire mirror is spawned through this same UFunction by the spawn
    // receiver, and this POST fires inside that call, before the actor exists to carry a mirror
    // mark.
    auto* s = LoadSession();
    if (!s || !s->connected()) return;
    if (coop::prop_echo_suppress::InMirrorSpawnScope()) return;

    void* actorClass = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(params) + g_classParamOff);
    // The ambient-prop mirror (the pinecone, stick and crystal spawner output, a keyless spawn).
    // Fast-reject everything else by exact class-pointer compare before any actor dereference.
    // Pile and clump grabs do not come through here: their deferred spawn is EX_CallMath, invisible
    // to this ProcessEvent hook, and they sync through the use-press and held-edge seams instead.
    if (!IsMirroredPropClass(actorClass)) return;  // fast reject (exact pointer compares)

    void* actor = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(params) + g_returnParamOff);
    if (!actor || !R::IsLive(actor)) return;               // spawn failed / dead

    // Dedupe: if this actor is already a tracked prop Element (an unexpected overlap with the
    // keyed init-observer path, or a double POST) skip; never broadcast two eids for one actor.
    // The processed-init mark below also makes a later init POST on this actor a no-op.
    if (PT::GetPropElementIdForActor(actor) != coop::element::kInvalidId) return;

    const std::wstring cls = R::ClassNameOf(actor);

    // Mint the keyless prop Element (a None key, so the eid is the cross-peer identity, the trash
    // clump precedent) and the init dedupe latch. Marking the init processed here is deliberate
    // double-broadcast prevention: these classes' init is blueprint-internal and never fires our
    // init POST observer, so it is a no-op today; if a recook ever made one observable, the latch
    // makes the init POST skip rather than double-send.
    PT::MarkProcessedInit(actor);
    PT::MarkPropElement(actor, L"", cls, PT::EnrollSource::kExpressSeam);
    const coop::element::ElementId eid = PT::GetPropElementIdForActor(actor);
    if (eid == coop::element::kInvalidId) {
        UE_LOGW("host_spawn_watcher: MarkPropElement gave kInvalidId for '%ls' -- "
                "skipping PropSpawn (Registry full?)", cls.c_str());
        return;
    }

    coop::net::PropSpawnPayload p{};
    p.className.len = 0;
    for (size_t i = 0; i < cls.size() && i < 63; ++i)
        p.className.data[p.className.len++] = static_cast<char>(cls[i]);
    p.key.len      = 0;   // key=None: the eid is the identity
    p.propName.len = 0;   // these classes carry their own mesh (no list_props row)

    // Read the spawn-transform param, not the actor's location: at the deferred-spawn POST the
    // actor exists but is not yet positioned (the transform is applied by the later finish, the
    // deferred two-step), so it sits at the origin until then, and a location read mirrored the
    // prop to the world origin. The wrapper's FTransform is the reflected param layout,
    // static-asserted, so the type-safe cast avoids hand-offset slips. Pure reads, thread-safe.
    const auto* xt = reinterpret_cast<const ue_wrap::FTransform*>(
        reinterpret_cast<const uint8_t*>(params) + g_xformParamOff);
    p.locX   = xt->TX; p.locY = xt->TY; p.locZ = xt->TZ;
    p.scaleX = xt->SX; p.scaleY = xt->SY; p.scaleZ = xt->SZ;
    // Quaternion to rotator in degrees, the standard engine conversion.
    const float qx = xt->RotX, qy = xt->RotY, qz = xt->RotZ, qw = xt->RotW;
    const float sinp  = 2.f * (qw * qy - qz * qx);
    const float sinpc = sinp > 1.f ? 1.f : (sinp < -1.f ? -1.f : sinp);
    constexpr float kRadToDeg = 57.29577951308232f;
    p.rotPitch = std::asin(sinpc) * kRadToDeg;
    p.rotYaw   = std::atan2(2.f * (qw * qz + qx * qy), 1.f - 2.f * (qy * qy + qz * qz)) * kRadToDeg;
    p.rotRoll  = std::atan2(2.f * (qw * qx + qy * qz), 1.f - 2.f * (qx * qx + qy * qy)) * kRadToDeg;
    p.chipType = 0;       // not trash
    // Single-player parity: the mirror spawns simulating, so it drops under the client's own
    // physics (the local fall is intentionally not synced). No heavy, frozen, static or sleep
    // reads: the spawner output is a fresh falling prop, and those bools may not be initialised
    // yet before the finish.
    p.physFlags = coop::net::propspawn_flags::kSimulatePhysics;
    p.initLinVelX = p.initLinVelY = p.initLinVelZ = 0.f;
    p.initAngVelX = p.initAngVelY = p.initAngVelZ = 0.f;
    p.elementId = static_cast<uint32_t>(eid);

    if (s->SendPropSpawn(p)) {
        // No save record: these ambient mirrors are broadcast KEYLESS (the eid is the identity, a
        // few lines up), and a record is addressed by Key. Nothing to carry either way -- a
        // spawner's fresh prop has no save state yet.
        UE_LOGI("host_spawn_watcher: MIRROR ambient spawn cls='%ls' eid=%u at (%.0f,%.0f,%.0f) "
                "-- client spawns + drops it under local physics",
                cls.c_str(), p.elementId, p.locX, p.locY, p.locZ);
    } else {
        UE_LOGW("host_spawn_watcher: SendPropSpawn failed for '%ls' eid=%u (channel busy?) -- "
                "client missed this spawn; despawn-watch still armed", cls.c_str(), p.elementId);
    }
    // Self-claim (an open connect-snapshot bracket must not sweep our fresh prop) and enrol the
    // death-watch for the lifespan expiry or consumption despawn.
    coop::join_membership_sweep::RecordClaimIfTracking(actor);
    WatchSpawnedProp(actor, p.elementId);
}

// The keyed spawn seam, a Func patch on the finish. A ProcessEvent POST observer here caught
// only the dispatched route (the sandbox menu, the toolgun); the drop and quick-slot place
// run the inventory's EX_CallMath finish, invisible to a POST observer, so drops waited for
// the safety census. The Func patch funnels every dispatch route, the pile-thunk precedent,
// and strictly supersedes the observer. The callback only enqueues: at the finish's return
// inside the take verb the key is still the placeholder (the load restores the saved key
// after the finish; the take bracket exists for exactly this), and the hand's view actor has
// not yet been written to the held slot, which the hand exclusion below needs. The drain, next
// pump tick, adopts once the whole blueprint call has completed. One express attempt per
// entry (the express latches the processed-init mark on first touch); a still-unkeyed actor
// falls to the safety census.
struct PendingFinishedSpawn {
    void*   actor = nullptr;
    int32_t idx   = -1;
};
std::vector<PendingFinishedSpawn> g_pendingFinished;  // GT-only
// A runaway backstop: the host's start-up burst no longer reaches the queue (the settle gate above),
// so this bounds a live burst.
constexpr size_t kMaxPendingFinished = 128;
size_t g_capDrops = 0;  // births the cap refused, for the settle drill
// A scope some caller opens around a call whose births it must name (CaptureBirths): every spawn finished inside it, on the
// game thread, is recorded here before any filter. Game thread.
bool g_captureBirths = false;
std::vector<ue_wrap::CachedObjRef> g_capturedBirths;

// The registered families (RegisterFamily), in registration order: the classes each owns, its birth callback and its
// drain. A fixed list, so the walk at a birth and at a drain allocates nothing.
struct Family {
    FamilyIsClassFn isClass = nullptr;
    FamilyBirthFn   onBirth = nullptr;
    FamilyDrainFn   onDrain = nullptr;
};
constexpr size_t kMaxFamilies = 4;
Family g_families[kMaxFamilies];
size_t g_familyCount = 0;
// The classes two families both claimed, said once each; past the memory's bound one line says further clashes go
// unsaid, so the warning never repeats per birth.
constexpr size_t kMaxSaidClashes = 8;
void* g_saidClashes[kMaxSaidClashes];
size_t g_saidClashCount = 0;
bool g_saidClashesFull = false;

// The family that takes a birth of `cls`: the first in registration order whose isClass matches. A later family that
// matches the same class is said, once per class, and never takes the birth.
const Family* FamilyOf(void* cls) {
    for (size_t i = 0; i < g_familyCount; ++i) {
        if (!g_families[i].isClass(cls)) continue;
        for (size_t j = i + 1; j < g_familyCount; ++j) {
            if (!g_families[j].isClass(cls)) continue;
            bool said = false;
            for (size_t k = 0; k < g_saidClashCount; ++k) said = said || g_saidClashes[k] == cls;
            if (!said && g_saidClashCount < kMaxSaidClashes) {
                g_saidClashes[g_saidClashCount++] = cls;
                UE_LOGW("host_spawn_watcher: class %p is claimed by families %zu and %zu -- family %zu takes its births",
                        cls, i, j, i);
            } else if (!said && !g_saidClashesFull) {
                g_saidClashesFull = true;
                UE_LOGW("host_spawn_watcher: %zu clashing classes said -- further clashes go unsaid", kMaxSaidClashes);
            }
            break;
        }
        return &g_families[i];
    }
    return nullptr;
}

void OnFinishSpawnFunc(void* /*context*/, void* /*srcObj*/, void* result) {
    if (!GT::IsGameThread()) return;
    auto* s = LoadSession();
    if (!s || !s->connected()) return;
    if (s->role() != coop::net::Role::Host) return;        // host-only broadcaster
    // The host's own world start-up is not a live edit: the game makes the level's props then, and the
    // join's capture, held until the world has settled, expresses them as they stand.
    if (!coop::host_world_settle::Settled() && !s->AnyWorldReadyPeer()) return;
    void* actor = result;
    if (!actor || !R::IsLive(actor)) return;
    if (g_captureBirths) g_capturedBirths.emplace_back().Set(actor);
    // Wire and display mirror spawns are marked before the finish and never enqueued, since
    // expressing a mirror as a fresh world prop is the dupe.
    if (coop::prop_echo_suppress::IsMirrorSpawn(actor)) return;
    // A registered family takes its births before the prop filter drops them: its classes are not Aprop_C. The first
    // family in registration order that matches takes it.
    if (const Family* family = FamilyOf(R::ClassOf(actor))) {
        family->onBirth(actor);
        return;
    }
    if (!ue_wrap::prop::IsDescendantOfProp(actor)) return;  // KEYED Aprop_C lineage only
    // The host's own rocket is shown to a client by its cue (coop/shots/shot_cue), never expressed as a world prop.
    if (coop::shots::HasShowCopy(R::ClassOf(actor))) return;
    if (coop::level_visit::InVisitedMap(actor)) return;    // a visited map's own prop
    // An actor the init seam already tracked has its row out; only a fall and a container's contents
    // are left to give it, so it is queued when it can fall (a spawn-menu barrel takes that route) or
    // is a container (a thrown one is rebound to its slot by its own loadData, and no verb marks it),
    // and dropped here otherwise, which keeps every other tracked birth out of the queue and its cap.
    const bool tracked = PT::GetPropElementIdForActor(actor) != coop::element::kInvalidId;
    if (tracked &&
        !(coop::prop_wire_parity::PhysFlagsOf(actor) & coop::net::propspawn_flags::kSimulatePhysics) &&
        !ue_wrap::container_inventory::IsContainer(actor))
        return;
    if (g_pendingFinished.size() >= kMaxPendingFinished) {
        ++g_capDrops;
        UE_LOGW("host_spawn_watcher: pending-finished cap %zu hit -- dropping %p (%s)", kMaxPendingFinished,
                actor, tracked ? "tracked: its fall and its contents are not given"
                               : "the safety census expresses it");
        return;
    }
    g_pendingFinished.push_back(PendingFinishedSpawn{actor, R::InternalIndexOf(actor)});
}

}  // namespace

void SetSession(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void RegisterFamily(FamilyIsClassFn isClass, FamilyBirthFn onBirth, FamilyDrainFn onDrain) {
    UE_ASSERT_GAME_THREAD("host_spawn_watcher::RegisterFamily");
    if (!isClass || !onBirth || !onDrain) return;
    for (size_t i = 0; i < g_familyCount; ++i)
        if (g_families[i].isClass == isClass && g_families[i].onBirth == onBirth && g_families[i].onDrain == onDrain)
            return;   // the same registration twice is one entry
    if (g_familyCount >= kMaxFamilies) {
        UE_LOGW("host_spawn_watcher: the family list is full (%zu) -- this registration is refused", kMaxFamilies);
        return;
    }
    g_families[g_familyCount++] = Family{isClass, onBirth, onDrain};
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_observerRegistered) return;

    // Throttle a retry to about once a second of the pump while GameplayStatics, or an ambient-prop
    // class the lane mirrors, does not resolve: a class miss walks the whole array.
    static int s_retry = 0;
    if (s_retry > 0) { --s_retry; return; }

    if (!g_beginDeferredFn) {
        void* gsCls = R::FindClass(P::name::GameplayStaticsClass);
        if (!gsCls) { s_retry = 60; return; }
        g_beginDeferredFn = ue_wrap::facts::Resolve(kRowBeginDeferredSpawn);
        if (!g_beginDeferredFn) {
            UE_LOGW("host_spawn_watcher: %ls.%ls not found -- disabled for process lifetime",
                    kRowBeginDeferredSpawn.Class(), kRowBeginDeferredSpawn.Name());
            g_observerRegistered = true;  // permanent give-up latch (don't re-walk)
            return;
        }
        g_classParamOff  = R::FindParamOffset(g_beginDeferredFn.Fn(), L"ActorClass");
        g_returnParamOff = R::FindParamOffset(g_beginDeferredFn.Fn(), L"ReturnValue");
        g_xformParamOff  = R::FindParamOffset(g_beginDeferredFn.Fn(), L"SpawnTransform");
        if (g_classParamOff < 0 || g_returnParamOff < 0 || g_xformParamOff < 0) {
            UE_LOGW("host_spawn_watcher: BeginDeferred ActorClass@%d ReturnValue@%d SpawnTransform@%d not found -- disabled",
                    g_classParamOff, g_returnParamOff, g_xformParamOff);
            g_observerRegistered = true;
            return;
        }
        // The finish, the keyed sandbox-spawn seam on the same GameplayStatics class. Non-fatal if
        // missing: the keyless pinecone detector on the deferred spawn is independent and still
        // installs.
        g_finishSpawnFn = ue_wrap::facts::Resolve(kRowFinishSpawningActor);
        if (g_finishSpawnFn) {
            g_finishReturnOff = R::FindParamOffset(g_finishSpawnFn.Fn(), L"ReturnValue");
            if (g_finishReturnOff < 0) {
                UE_LOGW("host_spawn_watcher: FinishSpawningActor ReturnValue param not found -- Q-menu keyed sync disabled");
                g_finishSpawnFn = {};
            }
        } else {
            UE_LOGW("host_spawn_watcher: FinishSpawningActor UFunction not found -- Q-menu keyed sync disabled");
        }
    }

    // Resolve the ambient-prop classes. A partial result is fine (unresolved slots stay null and
    // never match); retry until all bind, since they load on gameplay-level entry.
    if (!g_classesResolved) {
        size_t resolved = 0;
        for (size_t i = 0; i < P::name::kAmbientPropSpawnMirrorClassesSize; ++i) {
            if (!g_propClasses[i])
                g_propClasses[i] = R::FindClass(P::name::kAmbientPropSpawnMirrorClasses[i]);
            if (g_propClasses[i]) ++resolved;
        }
        if (resolved < P::name::kAmbientPropSpawnMirrorClassesSize) {
            s_retry = 60;
            return;  // wait for the full set before going live (no partial coverage)
        }
        g_classesResolved = true;
    }

    if (!GT::RegisterPostObserver(g_beginDeferredFn, &OnSpawnPost)) {
        UE_LOGE("host_spawn_watcher: RegisterPostObserver FAILED (observer table full?) -- disabled");
        g_observerRegistered = true;  // give up (don't retry a full table forever)
        return;
    }
    // The keyed spawn seam, the finish Func patch, non-fatal: the keyless pinecone detector above
    // is independent, so a failure here leaves it working. It catches every dispatch route: the
    // menu and toolgun route the old observer covered, and the EX_CallMath take route (the drop,
    // the quick-slot place, the inventory drop) it could never see.
    if (g_finishSpawnFn) {
        if (ue_wrap::ufunction_hook::InstallPostHook(g_finishSpawnFn, &OnFinishSpawnFunc)) {
            UE_LOGI("host_spawn_watcher: FinishSpawningActor Func-patched "
                    "(keyed spawn seam, all dispatch routes -- drop/place spawns adopt next tick)");
        } else {
            UE_LOGW("host_spawn_watcher: FinishSpawningActor Func patch FAILED (table full?) "
                    "-- keyed spawn seam off (pinecone keyless detector still active)");
        }
    }
    g_observerRegistered = true;
    UE_LOGI("host_spawn_watcher: POST observer registered on %ls @ %p "
            "(ActorClass@%d, ReturnValue@%d, %zu ambient-prop classes resolved)",
            kRowBeginDeferredSpawn.Name(), g_beginDeferredFn.Fn(),
            g_classParamOff, g_returnParamOff,
            P::name::kAmbientPropSpawnMirrorClassesSize);
}

void TickWatchedProps(coop::net::Session* s) {
    // Mutates the game-thread-only watch list and sends destroys. The caller is the pump on the
    // game thread, asserted locally so a future off-thread call site is caught at the boundary.
    // Peer-symmetric: each peer death-watches the ambient props it broadcast, and the watch list
    // only ever holds own spawns.
    UE_ASSERT_GAME_THREAD("host_spawn_watcher::TickWatchedProps");
    if (!s || !s->connected() || g_watched.empty()) return;
    for (size_t i = 0; i < g_watched.size();) {
        WatchedProp& w = g_watched[i];
        if (R::IsLiveByIndex(w.actor, w.internalIdx)) { ++i; continue; }
        // The actor died (the lifespan expired, or it was consumed): despawn the mirror.
        coop::net::PropDestroyPayload dp{};
        dp.key.len   = 0;        // key=None: eid-only
        dp.elementId = w.eid;
        s->SendPropDestroy(dp);
        UE_LOGI("host_spawn_watcher: watched ambient prop eid=%u died -> PropDestroy (despawn mirror)",
                w.eid);
        g_watched.erase(g_watched.begin() + i);
    }
}

// A birth this host simulates -- a spawn-menu prop in mid-air, a forage drop, a prop built from a
// client's intent -- falls under each peer's own physics, and two simulations of one fall part
// ways: a barrel that rolled on the host stood upright on the client. The fall goes out on the
// driven-prop stream until the body rests, and the stream's end parks every copy at the host's
// final pose. A birth that is not simulating and awake does not move and is left alone, and past the cap
// a burst of births -- a spawn-menu pile, an event's debris -- falls locally as it always did, so
// the stream's per-tick reads stay bounded.
namespace {
void CoastIfFalling(void* actor) {
    namespace pf = coop::net::propspawn_flags;
    // A prop a client threw is its thrower's to sync: its drop intent left a mark, and the election opens the row (the
    // grant goes out behind the spawn just expressed) in place of the host's coast. A refused election falls to the coast.
    if (coop::prop_syncer_host::ElectFromMark(actor)) return;
    if (PT::GetPropElementIdForActor(actor) == coop::element::kInvalidId) return;
    // The fall drill's red: a falling birth is not streamed, so no copy gets the host's final pose.
    static const bool s_noCoast = coop::config::ResolveFlag(coop::config_registry::rows::prop_fall_no_coast);
    if (s_noCoast) return;
    // Simulating and awake, which also means neither frozen, static nor asleep: a body born resting,
    // or one that has landed by the drain, opens no row.
    if (!(coop::prop_wire_parity::PhysFlagsOf(actor) & pf::kSimulatePhysics)) return;
    // Asked last, so a prop that would not coast anyway is never counted as refused; a birth stops short of the cap by the
    // rows a let-go and a body's push keep.
    if (coop::prop_drive_host::CoastCapReached(actor, "host birth", /*birth=*/true)) return;
    coop::prop_drive_host::Coast(actor, "host birth");
}

// The tick's share of the prop births queued at their finish.
void DrainPropQueue(coop::net::Session* s) {
    if (g_pendingFinished.empty()) return;
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) {
        g_pendingFinished.clear();
        return;
    }
    // A burst -- a spawn-menu pile, a container's loot -- is drained a few births a tick: each adopted
    // birth captures and sends its save record, one Blueprint dispatch and a serialise, and every client
    // lands those records on its own 8-a-frame apply budget. The rest wait in the queue, which each tick
    // re-checks for liveness at its top; a straggler not keyed yet gets those ticks to key.
    constexpr size_t kDrainPerTick = 8;
    const size_t take = g_pendingFinished.size() < kDrainPerTick ? g_pendingFinished.size() : kDrainPerTick;
    for (size_t i = 0; i < take; ++i) {
        const PendingFinishedSpawn& e = g_pendingFinished[i];
        if (!e.actor || !R::IsLiveByIndex(e.actor, e.idx)) continue;   // died before adopt
        // Marked as a mirror after our enqueue check: not ours.
        if (coop::prop_echo_suppress::IsMirrorSpawn(e.actor)) continue;
        // The local hotbar hand actor, the hold update's view spawn: display-only while held, and
        // the hand edge in the hand-item module expresses it if and when it is released into the
        // world. Never adopted here.
        if (e.actor == coop::hand_item::LocalHandActor()) continue;
        // Tracked since the enqueue (the init seam expressed it first): someone owns its row, and
        // only its fall and a container's contents are left to give it.
        if (coop::element::Registry::Get().EidForActor(e.actor) != coop::element::kInvalidId) {
            coop::props::container_birth::NoteHostBirth(e.actor);
            CoastIfFalling(e.actor);
            continue;
        }
        // The one-shot canonical express (the filters, the key gate, the payload, the self-claim).
        // It latches the processed-init mark on first touch, so this entry is spent regardless of
        // outcome; a still-unkeyed straggler falls to the periodic safety census.
        coop::prop_lifecycle::ExpressSpawnedProp(e.actor);
        if (PT::GetPropElementIdForActor(e.actor) != coop::element::kInvalidId) {
            UE_LOGI("host_spawn_watcher: spawn-seam adopted %p eid=%u (FinishSpawningActor "
                    "Func seam -- drop/place visible to peers this tick)",
                    e.actor,
                    static_cast<unsigned>(PT::GetPropElementIdForActor(e.actor)));
            // The record behind the row. The express above carries identity only, and a birth
            // sets its state AFTER FinishSpawningActor, in the same Blueprint call: a device's
            // eject loadDatas the disc from its slot JSON and writes its rows and read-writes
            // there. That call has returned by this drain, so the record is the real one. Without
            // it every client got the class default -- #39's report, run 1: nine of nine discs the
            // host ejected read EMPTIED on the client and INTACT on the host.
            coop::prop_save_data::PublishHostBirth(s, e.actor);
            // A container's contents are not in that record: its own lane publishes them.
            coop::props::container_birth::NoteHostBirth(e.actor);
            CoastIfFalling(e.actor);
        }
    }
    g_pendingFinished.erase(g_pendingFinished.begin(), g_pendingFinished.begin() + static_cast<std::ptrdiff_t>(take));
}

}  // namespace

void DrainPendingSpawns(coop::net::Session* s) {
    UE_ASSERT_GAME_THREAD("host_spawn_watcher::DrainPendingSpawns");
    DrainPropQueue(s);
    // Each family's drain runs, in registration order, after the tick's prop births, whether or not there were any:
    // a prop first expressed in this tick has its element id when the family reads it (a nail's end), and a family's
    // change is sent in a tick that had no prop birth, the usual one. Host only; the prop queue's own role guard ran
    // above.
    if (s && s->connected() && s->role() == coop::net::Role::Host)
        for (size_t i = 0; i < g_familyCount; ++i) g_families[i].onDrain(s);
}

size_t PendingCapDrops() { return g_capDrops; }

bool IsPendingSpawn(void* actor) {
    for (const PendingFinishedSpawn& e : g_pendingFinished)
        if (e.actor == actor) return true;
    return false;
}

namespace dev {
void CaptureBirths(bool on) {
    g_captureBirths = on;
    if (on) g_capturedBirths.clear();
}

const std::vector<ue_wrap::CachedObjRef>& CapturedBirths() { return g_capturedBirths; }

namespace {
std::unordered_set<uint32_t> g_spawnSent, g_spawnRefused;   // GT-only, armed by a drill

void OnPropSpawnSent(uint32_t eid, bool sent) {
    UE_ASSERT_GAME_THREAD("host_spawn_watcher::OnPropSpawnSent");
    (sent ? g_spawnSent : g_spawnRefused).insert(eid);
}
}  // namespace

void ArmSpawnRecord(bool on) {
    g_spawnSent.clear();
    g_spawnRefused.clear();
    coop::net::prop_spawn_hook::PropSpawnSentHook() = on ? &OnPropSpawnSent : nullptr;
}

bool SpawnSent(uint32_t eid) { return g_spawnSent.count(eid) != 0; }
bool SpawnRefused(uint32_t eid) { return g_spawnRefused.count(eid) != 0; }

bool Watches(uint32_t eid) {
    for (const WatchedProp& w : g_watched)
        if (w.eid == eid) return true;
    return false;
}
}  // namespace dev


void OnDisconnect() {
    g_watched.clear();
    g_pendingFinished.clear();
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::host_spawn_watcher
