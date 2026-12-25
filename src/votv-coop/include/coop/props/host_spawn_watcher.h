// coop/props/host_spawn_watcher.h -- the host's catch of the props its world bears, at the finish of their spawn.
//
// THE SEAM. A prop born of a deferred spawn runs its own init() from the construction script, dispatched BP-internally
// (EX_LocalVirtualFunction), past our ProcessEvent detour. Every spawn, on every dispatch route, finishes through the
// native UGameplayStatics::FinishSpawningActor, so a Func patch on it sees the drop, the quick-slot place, the spawn
// menu, the tool gun and a spawner's own graph. The callback only queues; the drain, a tick later, expresses the birth.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"

#include <cstddef>
#include <vector>

namespace coop::net { class Session; }

namespace coop::host_spawn_watcher {

// Cache the session pointer (the boot-lifetime Session -- session_holder pattern).
void SetSession(coop::net::Session* session);

// Idempotent: resolve GameplayStatics.FinishSpawningActor and patch its Func, the seam above. Called every net-pump
// tick: it waits for the class, then makes one attempt, and a failure is said once. The callback takes births on a
// connected host only.
void Install(coop::net::Session* session);

// Drain the FinishSpawningActor pending queue: express (prop_lifecycle::ExpressSpawnedProp)
// every finished keyed Aprop_C spawn that is live, still untracked, and NOT the local hotbar
// hand actor (the hand edge in coop/player/hand_item owns that actor's eventual world release),
// and publish the save record of each one it adopted (prop_save_data::PublishHostBirth). A birth
// that simulates and is awake, adopted here or tracked by the init seam before its finish, coasts
// on the driven-prop stream until it rests (prop_drive_host::Coast), at most prop_drive_rules::kMaxCoasting at once.
// ONE express attempt per entry, eight entries a tick -- an entry is spent when drained, so a
// still-unkeyed actor falls to the periodic safety census rather than being retried here, and a
// burst waits its turn in the queue rather than costing one frame. The registered families drain after the queue (see
// RegisterFamily). Host-side express; game thread (net-pump tick).
void DrainPendingSpawns(coop::net::Session* session);

// A family of actors that are not Aprop_C and still owe the peers their births (the building lane's walls, posters and
// nails). `isClass` says whether a class is the family's; `onBirth` is called at the finish of a spawn of such an
// actor, host only, before the prop filter would drop it, and only queues (the actor's own body has not finished);
// `onDrain` is called once per pump tick on the host, after the tick's prop queue, so a prop first expressed in that
// tick has its element id and a tick with no prop birth still drains the family. The family keeps its own queues and
// clears them with its own session end. The watcher holds a list of at most four families (a registration into a full
// list is refused and said), in registration order: the first family whose `isClass` matches a class takes its births,
// and a later family that also matches it is said once per class and takes nothing. The same three functions
// registered twice are one entry. Births and drains walk the list with no allocation. Game thread.
using FamilyIsClassFn = bool (*)(void* cls);
using FamilyBirthFn   = void (*)(void* actor);
using FamilyDrainFn   = void (*)(coop::net::Session* session);
void RegisterFamily(FamilyIsClassFn isClass, FamilyBirthFn onBirth, FamilyDrainFn onDrain);

// How many keyed births the pending queue's cap has dropped in this process. The settle drill reads
// it: with the start-up burst gated off, a drop here is a live burst the cap could not hold.
size_t PendingCapDrops();

// Is this birth still in the watcher's pending-finished queue, waiting for its drain (the express that sends its
// spawn)? A birth is queued where it finishes, inside the roll that made it, so once the roll has returned a birth that
// is not here has been drained or was never queued: nothing will send it later. A prop here has no element id yet unless
// the init seam tracked it first, so a nail's end in it is expressed at a later drain (building_nail::EndPending). Game thread.
bool IsPendingSpawn(void* actor);

// Clear per-session state: the pending queue and the session pointer. The hook stays patched; it gates itself on a
// connected host. Net disconnect.
void OnDisconnect();

namespace dev {   // the act drill's unpack steps read this
// While on, every spawn finished on the game thread is recorded, whatever the filters after it decide; turning it on
// clears the record. prop_act_host brackets an unpack's roll with it, so the record is exactly the actors that call made.
void CaptureBirths(bool on);
const std::vector<ue_wrap::CachedObjRef>& CapturedBirths();
// While armed, every PropSpawn the session's funnel took is recorded by its element id (coop/net/prop_spawn_hook.h):
// SpawnSent when the send entered the stream or the backlog, SpawnRefused when the session refused it. Arming clears the
// record; disarming leaves the seam null. A birth's eid is minted before its spawn goes out (the census walk mints with
// no send), so a drill that says "the spawn reached the peers" reads this, never the eid. Game thread.
void ArmSpawnRecord(bool on);
bool SpawnSent(uint32_t eid);
bool SpawnRefused(uint32_t eid);
}  // namespace dev

}  // namespace coop::host_spawn_watcher
