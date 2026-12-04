// coop/shots/shot_registry.h -- the shot actors this peer's own gun bodies made: each bolt, rocket or sticky bomb born
// inside a fire body, with the shot it belongs to. An entry holds its actor as a CachedObjRef, which carries the slot's
// serial, so a recycled slot never answers for the actor that held it before. Liveness is read from the object array's
// slot alone, at each Add: the entries whose actor is gone leave then, and the oldest leaves when the table is still
// full. No object-index listener is taken: that table has no free place, and a validated read needs none. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::shots::registry {

struct Info {
    uint8_t  slot;  // the peer slot that fired the shot
    uint16_t seq;   // its shot number, never 0
    uint8_t  row;   // its row's id
};

// At most this many actors are held.
inline constexpr size_t kCap = 64;

// Record `actor` as shot `info`. An older entry of the same address goes first (its slot was reused by this actor), then
// every entry whose actor is no longer alive, then the oldest if the table is still full.
void Add(void* actor, const Info& info);

// The shot `actor` was recorded under, when it is still the actor the entry was made for (its slot alive and under the
// serial it had at Add). False for any other object, including a recycled slot's.
bool Find(void* actor, Info& out);

// How many entries are held.
size_t Size();

void Clear();

}  // namespace coop::shots::registry
