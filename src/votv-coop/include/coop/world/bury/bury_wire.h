// coop/world/bury/bury_wire.h -- the receive boundary of the bury kinds (BuryState, BuryAsk, BuryAnswer, BuryCarry): the role, the
// sender, the op, the length and every field of the payload, before any lane holds it. The dispatcher (coop/dispatch/event_dispatch_bury) asks it first, so a row it refuses
// creates no state. Every refusal is counted by sender slot and said once per window (coop/net/refusal_tally.h).
// Gameplay layer (principle 7): no engine reads, wire values only. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::bury_wire {

// One admitted BuryState message: `op` says which member holds it (row for kMoundRow, hole for kHoleBorn, id for kMoundGone,
// kMoundPulled and kHoleGone, rows for kMoundDrainDone and kHoleDrainDone).
struct Message {
    uint8_t op = 0;
    coop::net::BuryMoundRowPayload row{};
    coop::net::BuryHoleBornPayload hole{};
    uint32_t id = 0;
    uint32_t rows = 0;
};

// Whether a BuryState op is a hole's (the dispatcher hands those to bury_hole_client, the mounds' to bury_client).
inline bool IsHoleOp(uint8_t op) {
    return op == coop::net::bury_op::kHoleBorn || op == coop::net::bury_op::kHoleGone || op == coop::net::bury_op::kHoleDrainDone;
}

// One admitted BuryAsk: its op, and the payload of that op (dig for kDig, use for kUse, fill for kFill, useCarried for kUseCarried,
// throwAsk for kThrow).
struct Ask {
    uint8_t op = 0;
    coop::net::BuryDigAskPayload dig{};
    coop::net::BuryUseAskPayload use{};
    coop::net::BuryFillAskPayload fill{};
    coop::net::BuryUseCarriedAskPayload useCarried{};
    coop::net::BuryThrowAskPayload throwAsk{};
};

// Reads a BuryAsk (`len` bytes, from `senderSlot`) into `out`. False, with the refusal counted, when the receiver is not the host, the
// sender is not a client's slot, the op is unknown, the length is not the op's, or a field is outside what the game can hold: a
// request id of 0, a class index past kBuryHoleClassCount, a matType past kBuryMatTypeCount, padding set, a place not finite or past
// the world bound; a use, fill or carried use naming hole id 0, a fill or carried use naming eid 0; a throw whose place is not finite or
// past the world bound, whose rotation is not finite or past a full turn either way, or whose velocity is not finite or past
// throw_bounds::kMaxShovelThrowCmS in magnitude.
bool AdmitAsk(const uint8_t* payload, size_t len, uint8_t senderSlot, bool hostRole, Ask& out);

// One admitted BuryAnswer: a refusal (with its reason) or a consumed item, naming the ask it answers.
struct Answer {
    uint8_t op = 0;
    uint32_t requestId = 0;
    uint8_t reason = 0;   // kRefused only
};

// Reads a BuryAnswer into `out`. False, with the refusal counted, when the receiver is not a client, the sender is not the host, the op
// is unknown, the length is not the op's, the request id is 0, or (a refusal) the reason is 0 or past bury_reason::kCount.
bool AdmitAnswer(const uint8_t* payload, size_t len, uint8_t senderSlot, bool hostRole, Answer& out);

// The chunks a held item's record completes to, at most: a record is at most prop_record_wire::kMaxRecordBytes behind its u16 length,
// at the transport's chunk size. A header that declares more is refused before any assembler reserves for it.
size_t CarryMaxChunks();

// Reads one BuryCarry chunk (`len` bytes, from `senderSlot`) into `out`. False, with the refusal counted, when the receiver is not the
// host, the sender is not a client's slot, the length is not a chunk's, the blob sequence (the ask's request id) is 0, the declared chunk
// count is 0 or past CarryMaxChunks, the index is past the count, or the used length is past the chunk's data.
bool AdmitCarryChunk(const uint8_t* payload, size_t len, uint8_t senderSlot, bool hostRole, coop::net::BlobChunkPayload& out);

// Reads `payload` (`len` bytes, from `senderSlot`) into `out`. False, with the refusal counted, when the receiver is not a client,
// the sender is not the host, the op is unknown, the length is not the op's, or a field is outside what the game can hold: a class
// index past kBuryClassCount, flags past kBuryFlagsMask, a place not finite or past the world bound, a yaw past 360 either way, a
// time or age outside 0 to 1e6, a name longer than kBuryNameMax, not well-formed UTF-8, holding a NUL, or with a byte past its length
// that is not zero, a grab row whose prop eid is 0, an id of 0; a hole row likewise: its class, matType, padding, place, rotation (a full
// turn either way), scale (each of three above 0, at most kBuryHoleScaleMax) and age (0 to 1e6).
bool Admit(const uint8_t* payload, size_t len, uint8_t senderSlot, bool hostRole, Message& out);

// A row's name as the engine's wide string (empty for nameLen 0), into `*out` (which may be null: a test). False when the name field
// is not well-formed UTF-8 or holds a NUL. Admit has refused such a row, so a client's decode of an admitted row succeeds.
bool NameOf(const coop::net::BuryMoundRowPayload& row, std::wstring* out);

// A mound's name as a row carries it: its UTF-8, cut at a character boundary to kBuryNameMax bytes when longer (`*fullBytes`, when
// given, is the length before the cut). The host writes it, and the client's near pass compares a copy's name through it, so a
// cut name still matches its mound.
std::string WireName(const std::wstring& name, size_t* fullBytes);

// A mound's place key as a hash: its class index and the float bits of its location, as grime_decal_wire::PlaceKey names a decal. The
// bind key of a client's row, and the term the bury drill sums into a digest of the mounds a peer holds.
uint64_t PlaceHash(uint8_t cls, const float (&place)[3]);

// Closes a window of refusals past its span; called every net-pump tick. Clear says an open window's sum now (the session's end).
void Flush();
void Clear();

}  // namespace coop::bury_wire
