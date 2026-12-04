// coop/world/spill_sync.h -- a spilled liquid's decal is the host's, and every peer has it where it landed.
//
// A cup, beer, wine or gas bottle spills through a grimeProjectile_C whose flight leaves a grime decal
// (ue_wrap/actors/grime_spill). Each peer would land its own at its own spot, so:
//   - HOST: a decal its projectile leaves is sent where it landed, with its turn and its dirt (SpillState).
//   - CLIENT: a decal its own projectile leaves is removed. When that liquid was in this player's hand, the decal is
//     sent to the host first (SpillIntent); the host checks its class (only the lane's table names one), its slot's budget, its
//     reach and, for a poo's splat, a poo near it, makes it and sends it back.
// A decal is made at the same transform on every peer, so grime_sync carries its cleaning as a saved decal's. A joiner gets
// every live spill again. A spill that just landed carries its splash, which every peer whose own flight did not land
// it plays. A pour's sound is sent too (SpillPour; a client's from a bottle in hand, SpillPourIntent). A bleeding body's
// marks ride this lane: a client keeps its own player's (effect_bloodLoss_C) and sends them to the host, and does not let
// fall a drop any other source lets fall (an NPC, a fish), counted in Blood().foreign; the host's mark arrives.
// UNTESTED LIMIT: no drill stages an NPC bleed, so that refusal has never run on a rig. Game thread.

#pragma once

#include "coop/session/subsystems.h"  // DisconnectEdge

#include <cstdint>

namespace coop::net {
class Session;
struct SpillPayload;
struct SpillPourPayload;
struct GrimeChange;
struct DecalBindPayload;
struct DecalDrainDonePayload;
}  // namespace coop::net

namespace coop::spill_sync {

void Install(coop::net::Session* session);

// The hook's install, the decals the hook saw, the inboxes.
void Tick();

// A client's receiver of the host's decal.
void OnState(const coop::net::SpillPayload& p);

// A client's receivers of the grime lane's three host messages (coop/interactables/grime_decal_client): each joins the decal
// inbox behind the words before it, and the tick applies the inbox in the order it arrived, so a decal's bind is applied after its
// own word is made or claimed, and a change after its bind. Past the inbox's grime cap a message is dropped, counted and said.
void OnGrimeChange(const coop::net::GrimeChange& change);
void OnDecalBind(const coop::net::DecalBindPayload& bind);
void OnDecalDrainDone(const coop::net::DecalDrainDonePayload& done);

// The host's receiver of a client's spill.
void OnIntent(int senderSlot, const coop::net::SpillPayload& p);

// Every live spill again, to a joiner.
void QueueConnectBroadcastForSlot(int slot);

// SessionEnd drops everything; LastPeerLeft, a host whose session lives on, drops what the departed peers held and keeps
// the host's replay records and its own flights.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// HOST: a slot left; its next occupant starts with full budgets (what its leaver spent is not charged to it), and a spill
// its hold drove here, still waiting on its word, stays the host's own.
void OnPeerLeft(int slot);

// A client's receiver of a pour the host heard or relays.
void OnPour(const coop::net::SpillPourPayload& p);

// The host's receiver of a pour from a bottle in a client's hand.
void OnPourIntent(int senderSlot, const coop::net::SpillPourPayload& p);

// How many splashes this peer played for spills another peer's flight landed, how many pours of other peers' bottles
// it played, and how many pours it sent. Read by the spill drill.
uint32_t SplashesPlayed();
uint32_t PoursHeard();
uint32_t PoursSent();

// DEV-DRILL ONLY: the fallen-leaves part of the lane, read by the clean drill's `leaves` arm. `watching` is the
// FinishSpawningActor watch being installed, `pending` the leaf decals it has seen that the lane's tick has not yet taken
// (a client removes them, the host sends them), `sent` the host's leaves the lane has taken, `peak` the most pending at
// once (a wind burst's size) and `dropped` the leaves past the pending cap, which no lane took. Game thread.
struct LeafTally {
    bool watching;
    uint32_t pending;
    uint32_t sent;
    uint32_t peak;
    uint32_t dropped;
};
LeafTally Leaves();

// DEV-DRILL ONLY: the blood and poo part of the lane, read by the spill drill's world steps. `pending` is the marks the
// lane's hook has seen that its tick has not yet taken (blood and poo), and each kind is counted apart: `taken` the marks
// it has taken (the host sent each, a client queued each for the host), `made` the ones this peer made from another peer's
// word (the host from a client's intent, a client from the host's state), `removed` the ones of this peer's own copies it
// removed, and `refused` the words of the host a client did not make (a class not loaded here). The blood kind carries no
// prefix and the poo kind `poo_`. `refused_all` is the words of another peer this peer did not make or took no further, of
// any kind (a class, a reach, a budget); `met` the host's words a client's tick has finished with (made, refused, or already
// here); `classes_loaded` the decal classes this process had not met and the lane loaded from its table; `unrouted` the
// decals the hook saw past the pending list's cap, which no lane took; `inbox_dropped` the host's words dropped at the door
// past the inbox's cap; `replayable` the words a joiner is sent now; `intents_dropped` the intents lost at a queue's cap before they were judged or sent. Counts only ever rise (all but `pending`, `replayable`). Game thread.
struct BloodTally {
    uint32_t pending;
    uint32_t taken;
    uint32_t made;
    uint32_t foreign;   // CLIENT: blood drops of another source (an NPC, a fish) the lane refused to let fall here
    uint32_t removed;
    uint32_t refused;
    uint32_t poo_taken;
    uint32_t poo_made;
    uint32_t poo_removed;
    uint32_t poo_refused;
    uint32_t refused_all;
    uint32_t met;
    uint32_t classes_loaded;
    uint32_t unrouted;
    uint32_t inbox_dropped;
    uint32_t replayable;   // HOST: the live rows a joiner would be sent now (the blood_replay_off arm sends no mark)
    uint32_t intents_dropped;   // HOST: a client's intents past the queue cap; CLIENT: this player's past the outbox cap
};
BloodTally Blood();

// DEV-DRILL ONLY: whether the lane loaded this decal class from its table (this process had not met it). Game thread.
bool LoadedFromTable(const wchar_t* className);

}  // namespace coop::spill_sync
