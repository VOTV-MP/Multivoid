// coop/world/bury/bury_use_wire.h -- the held item's record of a client's use of a hole, as BuryCarry chunks: the bytes and the chunk
// assembly that brings them to the host. Pure byte work, no engine access; what the record MEANS belongs to bury_use_host.
//
// The blob is one prop record in coop/props/prop_record_wire's form (`[u16 n][n bytes]`, filling the blob exactly), shipped through
// coop/net/blob_chunks under the Use ask's request id as the blob sequence. The ask (BuryAsk Use) rides the same ordered lane ahead of
// it, and the host joins the two by (sender slot, request id). The peer is not trusted: a header declaring more chunks than a record needs
// is refused before the assembler reserves for it (bury_wire::AdmitCarryChunk), a blob past its ceiling is refused when it completes,
// and the record's own bounds are prop_record_wire's.
//
// Principle 7: gameplay/network module, no engine access. Game thread.

#pragma once

#include "coop/net/protocol.h"
#include "ue_wrap/actors/save_record.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_use_wire {

// The host drops an ask whose record has not completed after kTailTtlMs, and sends a Consumed the link refused again for kConsumedOwedMs; a
// client's open use ends after both (kUseTtlMs), a bound on its resources and no verdict on the host.
inline constexpr uint32_t kTailTtlMs = 10000;
inline constexpr uint32_t kConsumedOwedMs = 30000;
inline constexpr uint32_t kUseTtlMs = kTailTtlMs + kConsumedOwedMs;

// CLIENT: the record shipped to the host under `requestId`, paced: its first four chunks go at once and the rest by Pump, four a tick, so a
// record of up to 150 chunks never lands on the shared ordered lane in one tick. False when the record is past its cap or its first
// chunks were not accepted. Game thread.
bool Send(coop::net::Session* session, uint32_t requestId, const ue_wrap::save_record::SaveRecord& record);

// CLIENT, every pump tick: four more chunks of the tails still being sent. A tail the link refuses is dropped and `onAbort` is told its
// request id (the host drops its ask at its TTL). With no session every tail is aborted. Game thread.
using AbortFn = void (*)(uint32_t requestId);
void Pump(coop::net::Session* session, AbortFn onAbort);

// HOST: one admitted chunk from `senderSlot`. Incomplete until the blob completes; then Ok with `requestId` the chunk's blob sequence and
// `out` the record, or Malformed with `why` (a blob past its ceiling, or one that does not parse as exactly one record). Game thread.
enum class Feed : uint8_t { Incomplete, Ok, Malformed };
Feed OnChunk(const coop::net::BlobChunkPayload& chunk, uint8_t senderSlot, uint32_t& requestId, ue_wrap::save_record::SaveRecord& out,
             const char** why);

// HOST, every pump tick: half-assembled tails older than the TTL are dropped. Cheap while none is held.
void Sweep();

// A peer left: its half-assembled tails go, so a recycled slot never merges into them.
void OnPeerGone(uint8_t slot);

// Session end: every half-assembled tail and every tail still being sent goes.
void OnDisconnect();

}  // namespace coop::bury_use_wire
