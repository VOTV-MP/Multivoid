// coop/world/spawner_roll_intent.h -- a spawner rolls round its own player's camera, and the host makes the thing.
//
// Two spawners run on every peer as the game made them, each rolling around the camera of player 0, which is the local
// player on each machine: the sus hole spawner (every 300 to 600 s, a point 100 to 500 m out, a hole if the ground is
// grass) and the cone spawner (every 15 to 25 s, a point 5 to 100 m out, a cone, food pinecone, stick or crystal if the
// ground is wood). A client's roll is its own player's, so a thing its game made would be that machine's alone. A pre
// hook on BeginDeferredActorSpawnFromClass refuses the birth (both graphs only pass the null on), reads the product and
// the place, and sends them to the host as a SpawnerRollIntent. The host makes the thing if the intent is honest, and
// it reaches every peer as any host birth does, the rolling client included: a hole by the fixture lane
// (coop/world/ambient_fixture_sync), a drop as a keyed world prop (coop/props/host_spawn_watcher).

// Precedent. MTA refuses a client's own explosion, the client asks, and the server judges it and tells every player
// near it, the asker too (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientExplosionManager.cpp:148-189,
// reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2831-2950). Here each family of roll has a budget of its
// own (Source's shape, coop/net/intent_queue.h), and the host also asks how far the place is from the client's body,
// which MTA does not.

#pragma once

#include "ue_wrap/core/slot_id.h"

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

// HOST: each client's intents wait in a queue per family (4 each) and run at the spawner's own pace. A refusal loses
// that roll, is counted by reason and said once for that client. A client that leaves and joins again is a new
// occupant: what was made for it stands, counted by nobody, so the bounds are the reconnect rate.
//   Hole: a burst of 2, then one in 300 s; 10000 to 50000 uu from the client's body, on grass by the host's own
//   down-trace within 200 uu of the named height, and at most 4 of that client's holes standing.
//   Drop (cone, food pinecone, stick): a burst of 2, then one in 15 s; within 10700 uu of the body (10100 and the pose
//   pad of coop/element/intent_authority). Crystal (either): one, then one in 600 s; the same ball, and only past day
//   10, or day 20 for the exploding one, as the graph itself rolls them. No ground is asked of a drop or a crystal.
// Beyond the holes, a hostile client gets at most two cones or sticks at once and then one in 15 s, and one exploding
// crystal in 10 minutes past day 20, at a point within 107 m of its body. An honest roll is lost when it is judged late
// (at a join the body may have left the ball) or when a drone's camera is far from the body.
namespace coop::spawner_roll_intent {

// A hole's end is not here: a hole ends by its own viewer's distance and view, which only each peer can judge for its
// own player, so no hole end crosses. A drop ends by its 600 s lifespan, told by the host at that end. The hook installs
// on the session's first tick, ahead of the world load, acts only while this process holds an active client session,
// and leaves a visited map's rolls to the visitor.
//
// The hook's install (client role only; the host pays nothing), armed only while this process holds a client session.
// Game thread.
void Install(coop::net::Session* session);

// Both roles, once per pump tick. CLIENT: the rolls waiting are sent once the world is announced ready. HOST: each
// client's queued intents are served, one head a family a tick at its budget. Game thread.
void Tick(coop::net::Session& session);

// HOST: a client's intent from the wire, as it came. A length that is not the payload's, a product past the table, a
// pad that is not zero, a place that is not finite or past kMaxCoord, or a slot out of range is refused as malformed,
// before the product indexes anything; else it is queued for Tick. Game thread.
void OnIntent(coop::net::Session& session, int senderSlot, const uint8_t* payload, size_t len);

// HOST: a dirt hole ended (its end of play, from the death seam): it no longer counts against the player it was made
// for. Game thread.
void OnHoleEnded(void* obj, ue_wrap::reflection::SlotId index);

// The session ended: the summary line, the counters, every queue and the waiting rolls, and the spawn hook disarmed.
// Game thread.
void OnDisconnect();

// The families of roll, each with a queue and a budget of its own.
enum Family : uint8_t { kHole, kDrop, kCrystal, kFamilyCount };

// [dev] Whether the spawn hook stands armed: a drill's own hook installed after it wraps it. Game thread.
bool Armed();

// Why an intent went nowhere, for the counters.
enum Reason : uint8_t {
    kMalformed, kQueueFull, kTooNear, kTooFar, kTooEarly, kStanding, kNoGrass, kNotMade, kReasonCount
};
const char* ReasonName(Reason why);

// Read-only, for the drill. A read of this session's totals.
struct Counters {
    uint64_t rolled = 0;    // CLIENT: births its own spawners began and the hook refused
    uint64_t lost = 0;      // CLIENT: refused rolls that found the outbox full
    uint64_t sent = 0;      // CLIENT: intents sent
    uint64_t received = 0;  // HOST: intents past the dispatcher
    uint64_t judged[kFamilyCount] = {};   // HOST: queued intents served to an end, made or refused
    uint64_t made[kFamilyCount] = {};     // HOST: things made
    uint64_t refused[kReasonCount] = {};  // HOST: by reason
};
Counters Read();

}  // namespace coop::spawner_roll_intent
