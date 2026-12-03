// coop/world/ground_hose_sync.h -- a laid garden hose is the host's, and every peer has it, tied to the same faucet and
// sprinkler.
//
// A hose is laid on one peer only: it follows that peer's own player until the coil finishes it (ue_wrap/actors/
// ground_hose). So the lane carries finished hoses, as the hose's own save record, and the host's copy is the one. What
// changes a finished hose is announced by the game, and the lane takes the announcements and polls none of it: the hose's
// finish, detachSprinkler and gen (the faucet's pickup) are script_gate watches whose POST names the hose, read at the
// next drain; a hose's end is the engine's end of play (ue_wrap/engine/actor_end_play); a world change clears the lane.
// The one poll is the client's states that wait for a faucet or sprinkler not bound yet (ground_hose_client.cpp, which
// names the seams checked). A save's hose finishing in the load and the lane's own apply are not a player's change. A send
// the transport refuses is tried again each second, the refused ones only; a broadcast with no world-ready client is none to
// send, and a joiner's set at its ready edge answers it. Adapted from Watchers of the Void's garden hose
// lane (ElvardFIC/WatchersOfTheVoid, MIT); see docs/credits.md. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
struct BlobChunkPayload;
}  // namespace coop::net

namespace ue_wrap::save_record {
struct SaveRecord;
}  // namespace ue_wrap::save_record

namespace coop::ground_hose_sync {

// The most points of a hose route the host takes from a client. The game has no bound: groundHose_C's `max` is the 50 cm
// laying step and nothing counts the points, so this one is ours. A route costs the host a spline mesh per point, a
// broadcast and an answer; the transport's bound (4504 points) is far past what a walked hose makes. The host's own hoses
// are not held to it.
inline constexpr size_t kMaxRoutePoints = 512;

// Why the host refused or dropped a client's route or removal. Each is counted, said once per reason and slot, and answered to
// the sender with the host's truth for that key (an answer: the host's hose as a state, or a gone), except LayingOnHost, which
// the host's own finish answers.
enum class Refusal : uint8_t {
    NotReady,       // the sender's world is not announced to the host
    NoBody,         // the sender has no puppet with a place
    Budget,         // past the sender's budget of intents
    QueueFull,      // the host's queue of intents is full
    Malformed,      // not a hose record, or one the wire grammar refuses
    NoHose,         // a removal of a key the host has no hose under
    LayingOnHost,   // the host's own player is laying that hose
    Reach,          // out of the sender's reach: a route's end, or the hose a route re-lays or a removal takes up
    NoFaucet,       // the faucet key names no faucet of this world
    FaucetTaken,    // the faucet holds another hose
    FaucetMoved,    // a re-lay names another faucet than the hose is tied to
    NotSprinkler,   // the sprinkler key names an actor that is no sprinkler
    SprinklerTaken, // the sprinkler holds another hose
    FarSprinkler,   // the last point is not at the sprinkler the route names
    KeyTaken,       // another actor holds the hose's key
    BadStart,       // the first point is not at the faucet's connector
    BadStep,        // two neighbouring points are further apart than a laid hose's
    TooLong,        // more points than kMaxRoutePoints
    LiveCap,        // the host holds the most hoses it lays for clients
    SenderCap,      // the sender holds the most
    NoClass,        // the host could not load the hose class
    SpawnFailed,    // the host could not make a hose
    ApplyFailed,    // the hose would not take the record
    CaptureFailed,  // the host could not read the hose a removal names
    kCount,
};
const char* RefusalName(Refusal why);

// What this peer sent, took and refused since the session began, read-only, for a drill and the session-end line. An
// "attempted" count is every send the lane meant to make, including one a red arm withheld and a retry; "sent" is the ones
// the transport took.
struct Counters {
    // HOST
    uint32_t statesAttempted = 0;   // GroundHoseState sends: a changed hose, a gone, an answer, a joiner's hose
    uint32_t statesSent = 0;
    uint32_t joinsAttempted = 0;    // the words a joiner is owed when it connects: a state for each hose, a gone for each it lost
    uint32_t joinsSent = 0;         // of them, the ones sent to it
    uint32_t routesLaid = 0;        // a client's routes laid or re-laid on the host
    uint32_t takesDone = 0;         // a client's removals done
    uint32_t refused[static_cast<size_t>(Refusal::kCount)] = {};   // by Refusal
    uint32_t answersSent = 0;       // the host's truth sent to a refused sender: only a word that went out is counted
    uint32_t answersDropped = 0;    // an answer or a join not sent: past the per-slot cap, or never taken in its tries
    uint32_t owedPending = 0;       // gauge: the words still owed to slots (answers and joins); 0 when each was sent or dropped
    // CLIENT
    uint32_t intentsAttempted = 0;  // GroundHoseIntent sends: this player's routes and removals
    uint32_t intentsSent = 0;
    uint32_t statesReceived = 0;    // the host's states and goners that parsed
    uint32_t statesWaiting = 0;     // gauge: of them, the keys not yet laid, dropped or gone here (one waits for an end)
    uint32_t statesApplied = 0;     // the host's hoses laid on this copy
    uint32_t answersApplied = 0;    // the host's answers to a refused route of this player, laid or found already so
};
const Counters& ReadCounters();

// HOST: a hose that changed is sent as a state (GroundHoseState), a hose that went as a gone, and a joiner is sent the set
// to itself alone. A client's finished hose (GroundHoseIntent, a route) is judged (ground_hose_judge): the host lays a
// record it builds from the checked points and the two keys, never the client's record, under the client's key or onto the
// host's hose of that key. A removal is checked against the sender's reach. A sender has a budget of intents, and the
// hoses the host holds that it laid for clients are capped, in all and per sender, and a client's route is capped in points
// (kMaxRoutePoints). Every refusal is counted by its reason, said once per reason and slot, and answered to the sender with
// the host's hose of that key (an answer op) or a gone; the answers are charged to the sender's reply budget by their chunks.
// CLIENT: the host's hose is laid on this copy, made if missing (the class loads when a state needs it), and tied to this
// world's faucet and sprinkler of the record's keys; the faucet's water, already shared, then runs it here too. A hose this
// player laid, re-laid, cut from its sprinkler or took up goes to the host, whose state answers. A state older than this
// player's change is dropped until the host has answered it, and the answer to a refused route is laid at once. A hose being
// laid here is left to its player. A state whose faucet or sprinkler is not bound here yet waits for it, as long as it
// takes, and is tried on a poll of the waiting states alone.
void Install(coop::net::Session* session);

// The drains and the inboxes, on either role.
void Tick();

// [dev] CLIENT: send `rec` as a route under its own key, as a forged client would. Nothing of it is checked here, and it is
// counted like any intent. False when this peer is no connected client or the transport took none. Game thread.
bool DevSendIntent(const ue_wrap::save_record::SaveRecord& rec);

// A client's receiver of the host's hoses.
void OnStateChunk(const coop::net::BlobChunkPayload& p, int senderSlot);

// The host's receiver of a client's hose.
void OnIntentChunk(const coop::net::BlobChunkPayload& p, int senderSlot);

// The host's hoses, to the joiner alone, and a gone for each hose its save holds that the host's world does not now: the
// join's reconcile of what changed between the cut and the ready edge (CaptureJoinKeys).
void QueueConnectBroadcastForSlot(int slot);

// HOST, the slot's save cut (coop/save/join_capture::TakeAtCut): the keys of the hoses standing now, kept for the slot's
// connect replay, which names gone to it each one the world no longer holds. A broadcast that finds no world-ready client has
// nothing to send, so the joiner's set is the one way a hose laid or taken up in its join window reaches it.
void CaptureJoinKeys(int slot);

// HOST: the slot's join fell to the stale fallback and takes no capture, so no earlier cut of the slot is read.
void ClearJoinKeys(int slot);

void OnPeerLeftSlot(int slot);

void OnDisconnect();

}  // namespace coop::ground_hose_sync
