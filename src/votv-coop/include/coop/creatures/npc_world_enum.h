// coop/creatures/npc_world_enum.h -- HOST-side enrolment of creatures and world actors.
//
// ONE domain concept: enrolling the host's creatures (Npc Element alloc + bound live actor +
// reverse-map entry, plus the EntitySpawn broadcast). Two members: the WALK over the world's creatures, for
// actors that loaded WITH the level before the catch installed, and the SPAWN CATCH, a Func patch
// on the deferred spawn, which every birth passes on every route, EX_CallMath included
// (docs/coop-dispatch-visibility.md).
//
// Consumes npc_sync's host-side lifecycle state through its public accessors only,
// plus the shared MirrorManager<Npc> singleton; it owns no private npc_sync state.
// Game thread.

#pragma once

#include <cstddef>

namespace coop::npc_world_enum {

// HOST-only PRE-EXISTING world-NPC enumeration: a kerfur already in the loaded save was never
// synced, because it loaded with the level before the catch installed. Look through the world's
// allowlisted-NPC actors that EXIST but are NOT yet coop-tracked, and register each as a host Npc
// Element (alloc + bind the live actor + reverse-map), but one in a visited map and one born this
// session for the host alone, which the spawn catch noted. Each one's EntitySpawn goes to the peers
// already connected and NOT to `joiningSlot`: npc_sync::QueueConnectBroadcastForSlot then mirrors
// every tracked NPC to the joiner, so the joiner gets the spawn once, from there; TickPoseStream
// streams them after. Idempotent (skips already-tracked actors). Called at the host connect edge,
// the one caller, with the joiner's slot. Returns the count newly registered. Game thread. Cold
// path: one object_index::InstancesWhere per call.
int RegisterExistingWorldNpcs(int joiningSlot);

// Patch the ufunction_hook Func-thunk onto the (already-resolved)
// BeginDeferredActorSpawnFromClass UFunction so births are CAUGHT (queued; see
// DrainPendingExSpawns). Every shared birth is queued, a creature's and a listed world actor's,
// but the ones each player's game makes for itself (coop/world/shared_births), whose creatures are noted so that the
// walk does not share them either. The catch fires
// PRE-Finish, with the transform still unset, which
// is why it only QUEUES; the drain enrolls next pump tick, when FinishSpawningActor has run and
// the transform is real. Called by npc_sync::Install once the UFunction resolves and the destroy
// observer is live, so an Element enrolled here gets its K2_DestroyActor close. Idempotent.
// Game thread.
void InstallExSpawnCatch();

// Drain the catch queue: enrol each still-live, still-untracked queued creature as a host Npc
// Element + broadcast EntitySpawn with its CURRENT (post-Finish) transform, savePersisted=0 (a
// birth in play happens after any join's load; no peer has a local twin), and hand a world actor
// to the world-actor sync. A creature in a visited map is left to its visitor. Host-only; called
// once per net-pump tick (TickPoseStream head), and by a drill that reads the eid in the call it
// spawned in. Cheap no-op when the queue is empty. Game thread.
void DrainPendingExSpawns();

// Is `actor`, a live actor, a caught birth that waits for the drain? Game thread.
bool BirthWaits(void* actor);

// Drop any queued-but-undrained entries, and, once the session no longer runs, the notes of the creatures born for
// the host alone. Disconnect edge (npc_sync::OnDisconnect): a stale queued address must never survive into the next
// session. Any thread.
void ClearPendingExSpawns();

// The queued-but-undrained entries, for the act drill: a caught spawn is enrolled by the drain
// that empties this, so a born NPC with no element once it reads 0 was never caught. Any thread.
size_t PendingExSpawnCount();

}  // namespace coop::npc_world_enum
