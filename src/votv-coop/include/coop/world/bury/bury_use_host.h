// coop/world/bury/bury_use_host.h -- the host's end of a client's use of a hole and of a fill. A client's use (BuryAsk Use) names a hole by
// its id and carries the held item's record as BuryCarry chunks under the ask's request id; a fill (BuryAsk Fill) names a hole and a ball.
// The receive boundary (coop/world/bury/bury_wire) has admitted the bytes; this module judges and runs. Gameplay layer (principle 7);
// game thread.

#pragma once

#include "coop/net/protocol.h"
#include "coop/world/bury/bury_wire.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_use_host {

// Stores the session pointer (the judge and its answers read it).
void Install(coop::net::Session* session);

// One admitted BuryAsk Use or Fill from client slot `slot` (HOST).
void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask);

// One admitted BuryCarry chunk from client slot `slot` (HOST).
void OnCarryChunk(uint8_t slot, const coop::net::BlobChunkPayload& chunk);

// Every net-pump tick (HOST): half-assembled tails past their TTL are dropped.
void Tick();

// A peer left: what it had asked and half sent goes with it.
void OnPeerGone(uint8_t slot);

// The session's end: says what this session judged, and forgets it.
void OnDisconnect();

}  // namespace coop::bury_use_host
