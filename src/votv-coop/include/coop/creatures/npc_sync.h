// coop/creatures/npc_sync.h -- the NPC sync foundation: the host's creatures, each an Npc Element
// told by class name along the chain, with its broadcast spawn and destroy. The install is idempotent
// and called every pump tick: the first call caches the session pointer, resolves the function, sets
// the destroy observer and the spawn catch (npc_world_enum); no class has to be loaded for it
// (coop/creatures/creature_class). A guest's own births are refused by coop/world/shared_births.
// The client-side receivers live in npc_mirror.h and consume the resolved function references through
// SetClientRefs, plus the session pointer through the accessor here; this file owns the destroy
// observer, the reverse map and the lifecycle.

#pragma once

#include "coop/element/element.h"  // ElementId (GetNpcIdForActor)
#include "ue_wrap/core/class_resolve.h"  // Family (NpcFamily)

#include <cstddef>
#include <cstdint>
#include <string>  // RegisterHostNpcSilent className

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::npc_sync {

// Cache the session pointer, once at boot, before the destroy observer is installed, so it reads
// through a stable pointer from its first fire.
void SetSession(coop::net::Session* session);

// The cached session pointer, for the client receivers, so they do not mirror a second atomic.
coop::net::Session* GetSession();

// Try to install the NPC seam: resolves the gameplay-statics class and the deferred-spawn
// function; logs and permanently disables if the engine function is missing. `session` must
// outlive the install; it lives for the process.
void Install(coop::net::Session* session);

// True once the install's attempt has completed and stopped retrying, while the host lifecycle may
// still be disabled separately. On a broken build (the deferred-spawn function or its params
// unresolvable) it latches true with nothing hooked. The creature test (creature_class) does not
// depend on it. Broader world-ready logic must never gate on the NPC seam being live. Game thread.
bool IsInstalled();

// True iff the install permanently disabled the host NPC lifecycle this process (the observer
// table was full, so no guaranteed destroy observer). The enrolment gates on this and
// IsInstalled before allocating an Npc Element, so it never leaks an Element no destroy observer
// can close. Atomic; any thread.
bool IsHostNpcSyncDisabled();

// The reverse lookup, a live or just-destroyed NPC actor to its eid, from the map the destroy
// observer gates on; kInvalidId when untracked. Mutex-guarded, any thread.
coop::element::ElementId GetNpcIdForActor(void* actor);

// Insert or overwrite the reverse-map entry GetNpcIdForActor reads. The world enumeration
// publishes the NPC it registered into this host map, so the destroy observer closes its
// lifecycle. Mutex-guarded; game thread. A no-op for a null actor.
void MapActorToNpcId(void* actor, coop::element::ElementId eid);

// The explicit destroy sync for an NPC actor whose K2_DestroyActor the PRE observer cannot see
// (a blueprint-internal call by name, as the kerfur's turn-off is): the PRE body exactly, the
// reverse-map erase, the deferred drain and the destroy broadcast. The actor is a map key
// only, never dereferenced, so a purged pointer is fine; a no-op when untracked.
void SyncDestroyedNpcActor(void* actor);

// The eid-keyed variant, for a creature whose element the caller names: its actor's end of play (a
// self-destroy the PRE never sees), or a conversion that made no successor. Keying by eid rather than
// through the actor map means a same-address slot rebind can never retire a different NPC: the map
// entry is erased only if it still maps to this eid. The same teardown and broadcast as the PRE; the
// actor is a map key only. A second call sends EntityDestroy again, so a caller that may be late asks
// the element first. Game thread.
void SyncDestroyedNpcByEid(coop::element::ElementId eid, void* actorKey);

// Registers a function told the eid of every NPC element the host retires: the destroy PRE, the retire by eid (an
// actor's end of play, a failed converge) and the turn-off converge's silent release (not the prop-form paths that
// release a kerfur's id). Called right after the element is drained, before any session check, so a host with no client
// is told too. Capacity 2; the same function twice is ignored (true); a full list returns false and says so once. A
// listener runs on the game thread and only posts; registration may come from any thread.
bool OnHostNpcRetired(void (*fn)(uint32_t eid));

// Told after each NPC EntitySpawn send attempt, by the two senders (npc_world_enum's enrol, and npc_pose_host's join
// snapshot per slot, on a success only): `className` and `classLen` are the spawned class (bytes, no terminator
// needed), `sent` whether any peer was sent it, `slot` the one peer the send reached (the join snapshot's), -1 for a
// live send, which reaches every world-ready peer. What a lane says of a creature goes out behind this, on the spawn's
// own lane, since the client's mirror is built by the spawn. Game thread.
using SpawnSentFn = void (*)(uint32_t eid, void* actor, const char* className, size_t classLen, bool sent, int slot);
// Capacity 2; the same function twice is ignored (true); a full list returns false and says so once. Game thread.
bool OnHostNpcSpawnSent(SpawnSentFn fn);
// The senders' call.
void NotifyHostNpcSpawnSent(uint32_t eid, void* actor, const char* className, size_t classLen, bool sent, int slot);

// The host kerfur conversion: register the turn-on output as a host Npc Element at its verb's
// return, ahead of the drain, without broadcasting a spawn; the sole wire signal for a
// conversion is KerfurConvert. Allocates, binds the actor and maps it. The host-range eid, or
// kInvalidId. Game thread.
coop::element::ElementId RegisterHostNpcSilent(void* actor, const std::wstring& className);

// The host kerfur conversion: release the dying NPC form's Element by eid without
// broadcasting a destroy (KerfurConvert carries the old eid). The destroy PRE minus the wire
// send. Game thread.
void ReleaseNpcElementSilent(coop::element::ElementId eid);

// The family a resolver caller names for an NPC: a class class_resolve loads on a wire name is accepted only
// when creature_class::IsCreature holds for it.
const ue_wrap::class_resolve::Family& NpcFamily();

// Clear the per-session state: the tracked-NPC map and the queued catches. The hooks stay
// installed; the made names and the function pointer remain valid across a disconnect.
void OnDisconnect();

// Host only, the connect snapshot: re-send an entity spawn (class and current transform) for
// every already-spawned Npc Element to the freshly connected client, so a joiner materialises
// mirrors of NPCs that spawned before it joined. The client's existing receiver materialises
// each, and the mirror install is idempotent. Elements whose actor is not yet bound are
// skipped. Game thread.
void QueueConnectBroadcastForSlot(int peerSlot);

// The host-only pre-existing world-NPC walk lives in coop/creatures/npc_world_enum.h and
// consumes this header's host-side accessors.

// Host only, per pump tick: read each live Npc Element's transform and publish the batch for
// the net thread to fan out as unreliable poses, so the client mirrors move. A cheap no-op off
// the host or with no NPCs. Game thread.
void TickPoseStream();

// The resolved spawn references, valid after the install completes and the classes resolve,
// exposed so the dev spawn tool can drive a host NPC spawn through the same function the spawn
// catch watches, so the host enrolment path runs exactly as for a real spawn. False if not yet
// resolved.
struct DevSpawnRefs {
    void* beginDeferredFn = nullptr;  // GameplayStatics.BeginDeferredActorSpawnFromClass
    void* finishSpawnFn   = nullptr;  // GameplayStatics.FinishSpawningActor
    void* gsCdo           = nullptr;  // GameplayStatics CDO (the call self)
};
bool GetDevSpawnRefs(DevSpawnRefs& out);

}  // namespace coop::npc_sync
