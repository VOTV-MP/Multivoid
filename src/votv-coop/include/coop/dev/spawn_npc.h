// coop/dev/spawn_npc.h -- DEV/TEST: spawn a kerfurOmega NPC on demand.
//
// Gameplay/dev layer. The ONLY programmatic NPC-spawn trigger in the mod -- VOTV NPCs spawn only
// from in-game purchase or scripted events, so without this the NPC-sync paths (host
// AllocAndInstall + broadcast, client mirror Install) have no autonomous-test coverage. Two
// triggers: the Tools window's Creatures tab, for hands-on use; and a
// trigger FILE named by env VOTVCOOP_SPAWN_TRIGGER: a watcher thread spawns once when the file
// appears and then deletes it. A test harness creates that file AFTER all peers connect, because
// NPC EntitySpawn is not part of the connect-edge replay. The spawn itself is this module's own
// SpawnNpcInFront, posted to the game thread by PostSpawnKerfur.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::dev::spawn_npc {

// Start the trigger-FILE watcher thread, IF env VOTVCOOP_SPAWN_TRIGGER is set
// (autonomous tests). No-op otherwise -- the menu is the hands-on spawn path.
// Gated by [dev] enabled (master). Call once from harness boot.
void Init();

// The Tools window's Creatures tab: spawn a kerfurOmega_C in front of the local
// player (host-side sync path). Safe to call off the game thread (the spawn is
// posted to it).
void SpawnKerfurOmega();

// Spawn `className` (an allowlisted NPC) at `at`, unrotated, through the same deferred pair, so the host's lane
// announces it; the actor, or null when the refs, the class or the spawn fail. `beforeFinish`, when given, runs on the
// begun actor before its BeginPlay. `bornBy`, when given, is the object the birth is run on and its world context, as
// that object's own graph births the class. A drill's entry: the caller is on the game thread, and on the host.
void* SpawnAt(const wchar_t* className, const ue_wrap::FVector& at, void (*beforeFinish)(void*) = nullptr,
              void* bornBy = nullptr);

// Test-spawn the classes the npc_sync allowlist added, in front of the host -- THE reliable mirror
// test. The game's wisps and ventCrawler events do not reliably produce a creature in front of the
// player: wisps arms an overlap box, and the eventer's ventCrawler lands in a far vent. See
// spawn_npc.cpp PostSpawnClass. Host-only (dev_gate); safe off the game thread.
void SpawnKillerWisp();
void SpawnVentCrawler();

// The Geom Octahedron is an ACharacter and rides the host-authoritative NPC spawn/pose/destroy
// lane. It is intentionally exposed as an entity tool (not an invented event-table row).
void SpawnGeomOcta();

// OWNER-ENTITY lane test (the Tools window's Creatures tab): spawn an eyer_C in front of the local player.
// eyer is NOT npc-allowlisted by design -- owner_entity_sync's catch at the spawn's finish records it
// as a LOCALLY-OWNED entity and announces it, so every peer materializes a brain-parked,
// collision-off display mirror. Host-only trigger (dev_gate); the client-owned direction is
// exercised by the native ticker roll.
void SpawnEyer();

// Killer Wisp cross-peer-kill TEST: spawn a killerwisp ON the first connected client puppet, so it
// acquires that PUPPET as its Target and exercises the host-detect -> neutralize ->
// WispGrab/WispTear -> client ragdoll-death + tear path (the wisp normally grabs whoever is
// nearest, which is the host). Host-only (dev_gate); no-op if no client is connected. Safe off the
// game thread (posted to it).
void SpawnKillerWispOnClient();

}  // namespace coop::dev::spawn_npc
