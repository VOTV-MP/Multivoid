// coop/world/bury/bury_wire.h -- the receive boundary of BuryState: the role, the sender, the op, the length and every field of
// the payload, before any lane holds it. The dispatcher (coop/dispatch/event_dispatch_bury) asks it first, so a row it refuses
// creates no state. Every refusal is counted by sender slot and said once per window (coop/net/refusal_tally.h).
// Gameplay layer (principle 7): no engine reads, wire values only. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>

namespace coop::bury_wire {

// One admitted BuryState message: `op` says which member holds it (row for kMoundRow, id for kMoundGone and kMoundPulled,
// rows for kMoundDrainDone).
struct Message {
    uint8_t op = 0;
    coop::net::BuryMoundRowPayload row{};
    uint32_t id = 0;
    uint32_t rows = 0;
};

// Reads `payload` (`len` bytes, from `senderSlot`) into `out`. False, with the refusal counted, when the receiver is not a client,
// the sender is not the host, the op is unknown, the length is not the op's, or a field is outside what the game can hold: a class
// index past kBuryClassCount, flags past kBuryFlagsMask, a place not finite or past the world bound, a yaw past 360 either way, a
// time or age outside 0 to 1e6, a name longer than
// kBuryNameMax or with a byte that is not printable ASCII or a byte past its length that is not zero, a grab row whose prop eid
// is 0, a hash row whose name is not 16 hex digits, an id of 0.
bool Admit(const uint8_t* payload, size_t len, uint8_t senderSlot, bool hostRole, Message& out);


// A row whose name crosses as a hash (kBuryFlagNameHash): the 16 lowercase hex digits in `name`, read into `*out` (which may be
// null: a test). False when the name field is not exactly those. SetNameHash writes them and sets the flag.
bool NameHashOf(const coop::net::BuryMoundRowPayload& row, uint64_t* out);
void SetNameHash(coop::net::BuryMoundRowPayload& row, uint64_t hash);

// A mound's place key as a hash: its class index and the float bits of its location, as grime_decal_wire::PlaceKey names a decal. The
// bind key of a client's row, and the term the bury drill sums into a digest of the mounds a peer holds.
uint64_t PlaceHash(uint8_t cls, const float (&place)[3]);

// Closes a window of refusals past its span; called every net-pump tick. Clear says an open window's sum now (the session's end).
void Flush();
void Clear();

}  // namespace coop::bury_wire
