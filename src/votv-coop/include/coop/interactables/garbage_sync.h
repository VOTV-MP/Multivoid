// coop/interactables/garbage_sync.h -- coop replication of VOTV's garbage and trash entities.
//
// The family spans Aprop_C derivatives -- the garbage bag, bin, container and gun -- and actors
// that are not Aprop_C at all: trashBitsPile, garbageClump, chipPile. Pickup is per-class: a
// physics-handle grab for the bags and bins, and collect-and-morph for trashBitsPile, where the
// pile destroys itself and spawns N individual items at the player.
//
// An open container's itemsInside is the host's and reaches every peer (coop/interactables/garbage_bin_sync). A client
// that authored it itself would walk a stale array left by a per-peer-divergent spawner roll, dereference a freed actor
// and crash. So Install() puts in two client-side guards: the container's blueprint body is cancelled, and the garbage
// spawners are cancelled, leaving the host's rolls the only ones.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::garbage_sync {

// Install both client-side guards. Idempotent, and retried until the classes load, on independent
// latches so one success does not pre-empt the other's retry.
//
// The container guard watches Aprop_openContainer_C::ReceiveTick at the script gate and cancels that body on a client,
// on every route: a class that inherits it, and a subclass whose own tick calls it (prop_bucket_C), whose own body
// still runs. Local pickup still works for the picker; the container's contents and pickup flags come from the host
// (garbage_bin_sync).
//
// The spawner guard cancels event_trashPiles' overlap, arirTrasher's trash and the base
// cleaner's BeginPlay on a client, so the host's rolls are the only ones -- named at the class
// that DECLARES it, so every variant cancels and no leaf silently resolves to nothing.
// tool_garbageSpawner is deliberately let through, being a per-shot player action, per principle 6.
// The underground spawner is not this guard's: it mints only dirthole_item_C, whose mounds are the host's
// (coop/world/bury), so its timer is refused on a client by coop/world/bury/bury_choke.
void Install();

// Session pointer carrier. Mirrors the prop_lifecycle::SetSession pattern
// so the interceptors and the watch can read the live role (host vs client)
// without touching engine state.
void SetSession(coop::net::Session* session);

// The session ended: says how many open-container tick bodies it cancelled, and counts the next from zero.
void OnDisconnect();

// The garbage container bodies cancelled in this process, for coop/dev/garbage_rejoin_drill.
uint64_t ContainerCancels();

}  // namespace coop::garbage_sync
