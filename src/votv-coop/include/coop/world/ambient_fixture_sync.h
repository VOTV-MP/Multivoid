// coop/world/ambient_fixture_sync.h -- one set of dirt holes, beehive branches, picnic warp arrows and murder kerfur
// graves: the host's.
//
// None of them moves, so the host sends each one's place once, a branch's or an arrow's end as the engine announces it
// (coop/world/ambient_births), and a grave's step again when it changes. A joiner is sent every fixture the host holds,
// then a census-end, by which it ends each loaded branch, arrow and grave nothing named.
//
// A branch is one branch by the key its nest was born with, kept after a player takes the nest; the nest is a prop and
// crosses on the prop lane. An arrow and a grave are one by their place. A client binds the loaded fixture that answers,
// and spawns a copy only when none does. A hole's end does not cross and an arrow fades: each peer ends its own by its
// own player's distance and view. A client's hexahive and beehive spawners are refused (coop/world/spawn_authority), and
// the hole its sus hole spawner rolls is made on the host (coop/world/spawner_roll_intent).

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net {
class Session;
struct AmbientFixtureStatePayload;
}  // namespace coop::net

namespace coop::ambient_fixture_sync {

void Install(coop::net::Session* session);

// Drain the fixtures' births and deaths, then send (host) or apply (client), on either role.
void Tick();

// HOST: a grave was dug: the next pass reads each grave's step again.
void Wake();

// HOST: the live grave the lane numbered `number`, or null.
void* ActorOf(uint32_t number);

// CLIENT: the host's number of a copy or a bound fixture, 0 for one the host has not named.
uint32_t NumberOf(void* actor);

// A client's receiver: the host's fixture, its end, or the census-end.
void OnState(const coop::net::AmbientFixtureStatePayload& p);

// Every fixture again for a joiner, to that slot alone, then its census-end.
void QueueConnectBroadcastForSlot(int slot);

// Read-only, for the drill: this session's totals.
struct Counters {
    uint64_t sent = 0;          // HOST: fixture messages sent
    uint64_t censusSent = 0;    // HOST: census-ends sent
    uint64_t loaded = 0;        // CLIENT: keyed branches the load brought
    uint64_t bound = 0;         // CLIENT: loaded branches bound to the host's branch by key
    uint64_t holeCopies = 0;    // CLIENT: hole copies spawned
    uint64_t branchCopies = 0;  // CLIENT: branch copies spawned
    uint64_t shipCopies = 0;    // CLIENT: warp arrow copies spawned
    uint64_t shipsBound = 0;    // CLIENT: loaded warp arrows bound to the host's by place
    uint64_t shipsLoaded = 0;   // CLIENT: warp arrows the load brought
    uint64_t shipsEnded = 0;    // CLIENT: loaded warp arrows the census-end ended (the host lacks them)
    uint64_t shipEnds = 0;      // CLIENT: warp arrow copies ended on the host's word
    uint64_t nestsBound = 0;    // CLIENT: nests given to a branch
    uint64_t hiveDropped = 0;   // CLIENT: branches that ended holding a nest, which the branch's end let stand
    uint64_t hiveGone = 0;      // CLIENT: branches that ended after their nest had already ended by the prop lane
    uint64_t censusEnds = 0;    // CLIENT: census-ends received
    uint64_t censusEnded = 0;   // CLIENT: loaded branches those census-ends ended
};
Counters Read();

// A client's copies go, for the world it stays in. On LastPeerLeft (a host whose last client left) the host keeps its
// fixtures and their numbers, and drops what the departed peers were owed; a world change drops the fixtures. Game thread.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

}  // namespace coop::ambient_fixture_sync
