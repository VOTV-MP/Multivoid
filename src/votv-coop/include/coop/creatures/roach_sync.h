// coop/creatures/roach_sync.h -- the host-authoritative roach-infestation mirror.
//
// Roaches are NOT actors: they are UStaticMeshComponent entries in the `roaches` TArray of the ONE
// world-anchored AcockroachMaster_C, capped at 128 by its CDO. The simulation is SHARED-WORLD state
// rather than a per-player effect -- nests spawn near FOOD props, roaches multiply at an existing
// roach's location, and calc(), driven from the master's ReceiveTick, moves each roach AND mutates
// shared props: it drains prop_food_C.foodData while eating, destroys depleted food and grows the
// roach's scale. Any peer can stomp one, producing a prop_deadRoach_C husk, or eat one. So a client
// running its own simulation diverges the shared food and roach state.
//
// The design mirrors STATE and drives the notify-free re-appliers, the serverbox shape. Principle
// 7: this is coop/ network logic, and every engine access goes through ue_wrap reflection and call.
// One concept, one folder -- a roach infestation is a creature system.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct RoachStatePayload;
struct RoachConsumedPayload;
}  // namespace coop::net

namespace coop::roach_sync {

// Cache the session pointer (boot-lifetime; the session_holder pattern).
void Install(coop::net::Session* session);

// Per-frame driver (TickGameplay, game thread).
//
// HOST: with a world-ready client, poll the roaches array four times a second (slower past two and a half pages) and send
// each a PAGED full snapshot -- RoachState carries a seq, a page, and per roach a location, scale and
// rotation -- on a population change, on a step or turn, and as a periodic keepalive. A client whose reliable backlog
// is not clear is skipped and gets the population as it then is, once clear.
//
// CLIENT, every frame: walk the roaches toward the last snapshot's poses (coop/creatures/roach_glide).
//
// CLIENT: an eat or a stomp is not tick-driven and stays native; the roach it removes is asked of the host as it goes
// (coop/creatures/roach_consume). Client SUPPRESSION itself lives in coop/world/spawn_authority: it refuses the
// cockroachMaster_C and ticker_roachSummoner_C ticks, summonRoach, and the three looping timer delegates, which fire
// independently of the tick.
void Tick();

// CLIENT receive: assemble the pages of one snapshot seq and apply when complete, checked to have
// come from the host. Game thread (event_feed drain).
//
// Applied by ORDINAL -- the k-th valid slot -- because both sides' arrays keep null holes, so an
// ordinal and not a raw index is the stable mapping. With equal counts it walks the components to the
// positions and rotations (roach_glide) and sets the scales; with differing counts it REBUILDS, calling the game's own
// deleteRoach(idx, crush=false) for every local roach and then addRoach(loc, size,
// bypassCheck=true) per snapshot entry, so the array, its count and its collision stay consistent
// with single-player.
void OnState(const coop::net::RoachStatePayload& payload);

// HOST receive: a client consumed a roach locally, by eating or stomping it -- delete the nearest
// live roach within the adjudication radius. The next snapshot converges everyone. Game thread.
//
// The dead-roach husk the acting peer spawns locally is NOT mirrored: its BeginDeferred runs inside
// the script function tryCrush, which ProcessEvent cannot see, and the husk is a 300 s cosmetic. A
// known gap, not a correctness hole.
void OnConsumedIntent(const coop::net::RoachConsumedPayload& payload, int senderPeerSlot);

// HOST: unconditional current-population snapshot to a world-ready joiner
// (the serverbox connect-replay shape).
void QueueConnectBroadcastForSlot(int slot);

// [dev], for the roach drill alone (game thread). CLIENT: what this peer has done with the host's snapshots and the look
// of its roaches. `applied` snapshots applied, `rebuilds` of them that deleted and re-added the population, `local` the
// roaches in the master's array, `tracked` the live ones this lane tracks, `burgers` of those whose mesh is the burger
// (read off the component), `rollSaw` the tracked roaches the last look roll passed over (0 before any roll),
// `intervalMs` the summoner's tick interval once read (0 before), `intervalFailed` the reads of it that failed. HOST:
// `pagesSent` RoachState pages sent, counted per client, `sendFailed` sends that failed, `skipped` snapshots a client was
// skipped for, its reliable backlog not clear.
struct DevReading {
    uint32_t applied = 0;
    uint32_t rebuilds = 0;
    int local = 0;
    int tracked = 0;
    int burgers = 0;
    int rollSaw = 0;
    long long intervalMs = 0;
    uint32_t intervalFailed = 0;
    uint32_t pagesSent = 0;
    uint32_t sendFailed = 0;
    uint32_t skipped = 0;
};
DevReading DevRead();

// [dev]: this peer's own roach cap (the master's maxAmount, which its addRoach checks). False when unresolved.
bool DevSetMaxAmount(int value);

// [dev], HOST: the game's own addRoach at a point, with the distance check bypassed (the floor trace stays). True when the
// master's array gained a roach.
bool DevAddRoach(float x, float y, float z);

// Session teardown: clear assembly buffers, baselines, and the tracked set.
void OnDisconnect();

}  // namespace coop::roach_sync
