// coop/creatures/erie_sync.h -- a client's acts on the living Erie are the host's to run.
//
// The living Erie (eriePlushLive_C, and its evil and good forms) is the host's: a client's copy is a world-actor mirror
// whose own spawning bodies are refused (coop/world/spawn_authority) and whose host's births cross by the ex-spawn
// catch (coop/creatures/npc_world_enum). A client player's act on its copy runs nothing there: its feed (playerUsedOn,
// the hand's food), its hit (addDamage by its own player) and its cut (slice) are cancelled and asked of the host
// (EriePlushAsk, chunked: op, request, the Erie's element id, the cut's `clean`, and for a feed the held item's record).
// HOST: the ask is queued per sender and judged (the sender in its world and alive, its body within reach of a live
// living Erie), then run on the host's Erie inside the sender's requester-feedback scope: the feed with a copy of the
// item built in the sender's puppet's hand (coop/player/hand_carry), the hit as the Erie's bonked, the cut as its
// slice. Every ask is answered to its sender (EriePlushAnswer); a fed one ends the client's own item. The pick-up
// (action 7) drags the Erie off as an erieDrag_C into the picker's hand, which no hand of a client carries for the
// others: a client's is cancelled and asks nothing. Join: the game saves the living Erie, so a save load makes one on every
// machine. The host enrols its standing Eries on the world-actor lane at the session's start, the join snapshot carries
// them, and a joiner retires its own save's twins at the snapshot's end. A leaver's half-sent ask goes with its slot.

#pragma once

#include "ue_wrap/actors/save_record.h"

#include <cstdint>
#include <vector>

namespace coop::net {
class Session;
struct BlobChunkPayload;
struct EriePlushAnswerPayload;
}  // namespace coop::net

namespace coop::erie_sync {

// The acts a client asks of the host.
enum Op : uint8_t { kFeed = 1, kHit = 2, kCut = 3 };

void Install(coop::net::Session* session);

// The watches, retried until settled; on the host, one queued ask a sender is judged. Game thread, once a tick.
void Tick();

// HOST: one chunk of a client's ask, from the dispatch.
void OnAskChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot);
// CLIENT: the host's answer to one of this client's asks, from the dispatch.
void OnAnswer(const coop::net::EriePlushAnswerPayload& p);

// CLIENT: the join snapshot ended (event_feed's SnapshotComplete): this joiner's own save-loaded living Eries are retired.
void OnJoinSnapshotComplete();

void OnPeerLeftSlot(int slot);
void OnDisconnect();

// Why the host refused an ask: each reason is counted under its own name.
enum class Why : uint8_t {
    Malformed, QueueFull, NotWorldReady, Dead, SeamsRefused, NoErie, OutOfReach, NotHeld, NotRun, NotEaten, kCount
};
const char* WhyName(Why w);

// An ask as the wire carries it: what a client's gate sends, and what the Erie drill's forged arm sends of its own.
std::vector<uint8_t> EncodeAsk(Op op, uint32_t request, uint32_t eid, bool clean,
                               const ue_wrap::save_record::SaveRecord* record);
// CLIENT: an encoded ask sent to the host. False when the session refused it.
bool SendAsk(const std::vector<uint8_t>& blob);

// What this peer has done with the lane since the process began, for the Erie drill (coop/dev/erie_drill). CLIENT:
// `asked`, the acts it cancelled and sent; `pickUps`, the pick-ups it cancelled; `answers` and `fed`, the host's
// answers and the feeds among them. HOST: per sender slot, the asks taken whole (`received`) and the ones judged
// (`served`); `done` per op; `refused` and `refusedBy` each under its reason.
struct Counts {
    uint32_t asked = 0, pickUps = 0, answers = 0, fed = 0;
    uint32_t received[16] = {};
    uint32_t served[16] = {};
    uint32_t done[4] = {};
    uint32_t refused = 0;
    uint32_t refusedBy[static_cast<int>(Why::kCount)] = {};
};
Counts GetCounts();

}  // namespace coop::erie_sync
