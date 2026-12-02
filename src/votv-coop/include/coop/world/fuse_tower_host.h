// coop/world/fuse_tower_host.h -- the host's half of coop/world/fuse_tower_ops: the ops a client sent, taken in
// their sender's order within reach and at a bounded rate, each claim answered by the rows; the fuses a sender spent.
// Internal to the fuse tower lane: fuse_tower_ops.cpp is the one includer, and its public functions (OnOp, FillAcks,
// RefusedTold, RefusedPending, OnPeerLeft, OpsRefused) are declared in coop/world/fuse_tower_ops.h. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::fuse_tower_ops {

// A slot's ops wait in a queue of this size; one past it refuses the queue.
constexpr size_t kMaxQueued = 32;
// A client keeps at most this many claims unanswered (its pulls and inserts the host has not told it of): one past
// it is refused at its own gate. A queue-full refusal then pushes no more refused claims than the client holds, and
// the refused queue never overruns.
constexpr size_t kMaxUnansweredClaims = kMaxQueued;

// `a` is later than `b` in a 16-bit sequence that wraps.
inline bool SeqAfter(uint16_t a, uint16_t b) { return static_cast<int16_t>(static_cast<uint16_t>(a - b)) > 0; }

inline bool IsClaim(uint8_t op) { return op == coop::net::kFuseTowerOpPull || op == coop::net::kFuseTowerOpInsert; }

inline const char* OpName(uint8_t op) {
    switch (op) {
    case coop::net::kFuseTowerOpButton:  return "button press";
    case coop::net::kFuseTowerOpLever:   return "lever";
    case coop::net::kFuseTowerOpRetract: return "panel retract";
    case coop::net::kFuseTowerOpReset:   return "reset lever";
    case coop::net::kFuseTowerOpPull:    return "fuse pull";
    case coop::net::kFuseTowerOpInsert:  return "fuse insert";
    default:                              return "?";
    }
}

// A client's destroy this host applies: a good fuse its sender spent within reach of a tower's fuses is a spend there.
void HostOnDestroyHeard(coop::net::Session* s, int senderSlot, void* actor);

// A client's op: the receive boundary, then taken at once or queued.
void HostOffer(coop::net::Session* s, const coop::net::FuseTowerPayload& p, uint8_t sender);

// The ops that waited for the towers, their sender's body, a spend or their turn, taken in each slot's order.
void HostDrainWaiting(coop::net::Session* s);

// The host's totals for the session-end line.
struct HostCounts { uint64_t taken, outOfReach, staleSeqs, refunds; };
HostCounts HostCountsNow();

// A session ends: the waiting ops, the rate buckets, the spends and the totals go.
void HostSessionEnd();

}  // namespace coop::fuse_tower_ops
