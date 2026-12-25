// coop/creatures/npc_mirror.h -- the client-side NPC mirror: materialisation, teardown and the
// pose drive. npc_sync owns the engine-side resolution and the host broadcasts; this module
// owns the client receiver state and the wire dispatch, and depends on npc_sync in one
// direction: the session, the allowlist gate and the refs pushed through SetClientRefs. Its own
// spawn is held in a mirror scope, which the guest's birth rule lets through.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net {
struct EntitySpawnPayload;
struct EntityDestroyPayload;
}  // namespace coop::net

namespace coop::npc_mirror {

// The resolved UFunction references the receivers need, populated by the npc_sync install once
// the engine primitives resolve. A member may be null or -1 if its own resolution failed; the
// receivers validate each field at call time and drop the packet with a warning on a miss.
struct ClientRefs {
    void*   spawnFn             = nullptr;  // UGameplayStatics::BeginDeferredSpawnFromClass
    void*   finishSpawnFn       = nullptr;  // UGameplayStatics::FinishSpawningActor
    void*   gsCdo               = nullptr;  // UGameplayStatics CDO (Self for ProcessEvent)
    int32_t spawnReturnParamOff = -1;       // 'ReturnValue' param offset on spawnFn
    void*   k2DestroyFn         = nullptr;  // AActor::K2_DestroyActor
};

// Push the resolved refs into the receiver module; called by the npc_sync install when the
// resolution succeeds, and safe to repeat. Game thread only, like the receivers (the event feed
// posts them there), so plain storage suffices.
void SetClientRefs(const ClientRefs& refs);

// The client-side receiver for a host EntitySpawn. Looks up the actor class by name, validates
// it against the NPC allowlist, and routes by whether the client has a local twin: a
// host-spawned transient is fresh-spawned here; a save-persisted NPC (the kerfur, which the
// joining client also loaded from the transferred save) is handed to npc_adoption for a
// deferred class-match adoption of its local twin, whose save key is random per peer, so only
// class plus untracked-local is portable. A retire tag arms the teardown of a stale off-prop
// mirror. From the host alone: the host's receive edge refuses a client's copy (client_authorship.h).
void OnEntitySpawn(const coop::net::EntitySpawnPayload& payload);

// Fresh-spawn a host NPC mirror: a deferred spawn and finish of a new actor of `actorClass`,
// parked (character ticks off, the kerfur AI timers neutralised) and installed as mirror
// `elementId`. The class must already be resolved and allowlist-validated. Also npc_adoption's
// timeout fallback when a save-persisted NPC's local twin never materialised. The begun actor is
// stamped as the class's native spawner stamps it (ue_wrap/actors/spawner_stamp.h) before it is
// finished; a stamp that cannot be written destroys the begun actor and returns false, as every
// other failure does: a mirror that would end this machine's game is never finished. `hostHidden`: the host's copy is
// hidden, so the mirror is from its birth. Game thread; requires SetClientRefs to have run.
bool SpawnFreshNpcMirror(const std::wstring& classW, void* actorClass, uint32_t elementId,
                         float locX, float locY, float locZ,
                         float rotPitch, float rotYaw, float rotRoll, bool hostHidden,
                         float scaleX = 1.f, float scaleY = 1.f, float scaleZ = 1.f);  // the spawn scale, sanitised by the caller; the adopt paths bind existing actors

// The client-side receiver for a host EntityDestroy: takes the mirror out of the manager,
// destroys its actor and drops it; the destructor unregisters from the Registry.
void OnEntityDestroy(const coop::net::EntityDestroyPayload& payload);

// Full sweep: destroy every bound client-mirror actor and drain the manager; each destructor
// unregisters outside the manager mutex, so the lock order against the Registry is safe.
// Called from the npc_sync disconnect. Game thread only.
void DrainClientMirrors();

// Client world-swap teardown: drop every client mirror whose actor a level load freed (the host
// sends no EntityDestroy for a client world swap). Release only, no destroy; live mirrors are
// kept. Without it a world swap after the announce could not re-mirror or re-adopt the same
// host eid, since the receivers early-return on a stale Element at that id. Game thread only.
void PruneDeadClientMirrors();

// Client-side reconciliation: destroy every live allowlisted NPC actor on this client that is
// not a host-streamed mirror. Such an actor is a ghost: a save-load NPC the host does not stream
// (the guest's birth rule lets the save load bear them), or one born before the rule's hook went
// on. Returns the count.
// Order-independent of mirror arrival: a tracked mirror is kept whether it materialised before
// or after the sweep, so it may run any time after the allowlist resolves. A no-op off the
// client. Game thread; one pass over the world's creatures per call, fired once per announce.
int DestroyUntrackedClientNpcs();

// The client pose drive: drain the latest EntityPose batch, open an interpolation window per
// NPC, then advance and drive every live mirror so they move and animate. A no-op on the host
// or with no mirrors. Every gameplay tick on the game thread.
void TickClientNpcs();

// The drive alone: every live mirror advanced and driven from its open window, with no batch taken and no adoption or
// sweep run. A no-op on the host. TickClientNpcs calls it. Game thread.
void StepMirrors();

}  // namespace coop::npc_mirror
