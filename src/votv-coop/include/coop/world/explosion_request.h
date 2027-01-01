// coop/world/explosion_request.h -- a client's explosion requests, and the host that receives them. A client's own game
// dissolves the explosions it would spawn (coop/world/explosion_sync.h); what its own player caused is asked of the host
// as an ExplosionRequest, on the one ordered lane, never relayed. A rocket's or a sticky bomb's request names its shot,
// the ShotReport the client's gun body sent (coop/shots): the shot is judged there, the blast here. An ATV the client
// syncs that exploded (explosion_request_atv.cpp) is its own kind, AtvExplodeRequest.
//   - CLIENT (explosion_request_client.cpp): the dissolved birth of an explosion whose source the player owns (a
//     projectile, a grenade, the pilled body, a desk's blast over a module, an ATV) is its request. A projectile's goes
//     through the shots outbox, behind its shot's report; the outbox tells this lane, through hooks, what became of each.
//   - HOST: each is checked strictly -- length, the source classes the game's Blueprints produce, a shot number in
//     1..0xFFFF, finite floats, a field the kind does not use zero -- and queued on its sender's slot, then judged one
//     per token of its queue's own bucket (explosion_request_host.cpp; an ATV's sender must be its syncer) and spawned
//     natively. A projectile's blast is bounded by the judged shot it names (coop/shots/shot_judge.h). A sender whose
//     world is not ready is refused at the receive. Every refusal is counted by reason; a slot's state ends with its
//     occupant.
//   - The source classes (ue_wrap/world/explosion_source.h) are resolved on a client only; the counters are public. Game thread.

#pragma once

#include "coop/world/explosion_recipe.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::explosion_request {

// Why a message was refused, one counter each.
enum class Refusal : uint8_t {
    Malformed, QueueFull, NotWorldReady,
    UnknownShot, Reach, NoExplosive, HandBound, NoPuppet, PuppetDead,
    Unresolved, SpawnFailed,
    NotSyncer, Blown, UnknownAtv, NoTp, NotHot,
    Count
};

// Snake case: "malformed", "queue_full", "not_world_ready", "unknown_shot", "reach", "no_explosive", "hand_bound",
// "no_puppet", "puppet_dead", "unresolved", "spawn_failed", "not_syncer", "blown", "unknown_atv", "no_tp", "not_hot".
// unknown_shot: a projectile's request named a shot that was never judged, was refused, is past its life, was evicted, or
// has blasted already. not_hot: the desk's blast was asked for while the host's own desk is not on.
const char* RefusalName(Refusal r);

// What this process's half of the lane has counted since the session began. The per-kind arrays are indexed by the
// request's kind less one: 0 projectile, 1 hand, 2 self, 3 atv. The shots themselves are counted by the shots lane
// (coop/shots/shot_counters.h).
struct Counters {
    // The host: refusals by reason, requests accepted, the ticks a judge returned Wait for a hand state still owed (a
    // head that waits again counts again; the wait on a shot still queued is not counted), ATV requests accepted from the
    // syncer a hand-back had just replaced, and ATVs marked blown (the mark itself can clear within a frame: a trap death
    // at health 0 re-arms on the killer's next report, so a reader counts marks instead of polling the mark).
    uint64_t refused[static_cast<int>(Refusal::Count)];
    uint64_t requestsAccepted[4], waited, lateAccepted, atvBlownMarked;
    // The host: the latest blast the shot, hand and body judges accepted (its sender's slot, its srcClass and its
    // place), read by a developer's drill.
    struct Accepted { uint8_t slot, srcClass; float at[3]; } lastAccepted;
    // The client: requests sent, messages dropped unsent (a location that did not read, a send that failed, a queue that shed
    // a request or its shot), projectiles other than a host's copy that exploded with no shot sent, and ATV explosions born
    // while the hit guard's owned set was not published (a tick's early return, a world change in flight): no request could
    // be made for them and the blast was dissolved.
    uint64_t requestsSent[4], clientDropped, unmappedProjectile, atvBirthUnowned;
};
Counters GetCounters();

// Store the session and take the shots outbox's hooks; idempotent, called every load tick.
void Install(coop::net::Session* s);

// On a client resolve the source classes; flush the refusal tally and, on the host, serve each slot's three queues.
void Tick();

// A new world: every slot's queues are forgotten. The counters and one-shot logs stay.
void OnWorldChange();

// Log the accepted, sent and refusal counts, then clear every per-slot state, the client half's state and the
// counters.
void OnDisconnect();

// Host receive: raw bytes, as the dispatch hands them; the format check and its refusal live here.
void OnRequestReceived(int senderSlot, const uint8_t* bytes, uint16_t len);
void OnAtvRequestReceived(int senderSlot, const uint8_t* bytes, uint16_t len);

// Client: the dissolved birth of an explosion whose spawning Blueprint is sourceObject; sends at most one request.
void OnClientBirth(void* sourceObject, void* explosionActor);

// Client, first in OnClientBirth: the dissolved explosion of an ATV this client owns the tick of (an ATV's own
// `explode`) is asked of the host as an AtvExplodeRequest, and the birth is then handled: true. Any other source: false.
bool OnClientAtvBirth(void* sourceObject);

}  // namespace coop::explosion_request
