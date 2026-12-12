// coop/shots/shot_registry.h -- the shot actors this peer's own gun bodies made: each bolt, rocket or sticky bomb born
// inside a fire body, with the shot it belongs to. An entry holds its actor as a CachedObjRef, which carries the slot's
// serial, so a recycled slot never answers for the actor that held it before. Liveness is read from the object array's
// slot alone, at each Add: the entries whose actor is gone leave then. No object-index listener is taken: that table has no
// free place, and a validated read needs none. When the table is full the oldest entry that is not a sticky bomb goes;
// a sticky bomb goes only when every entry is one, since its blast is still to come and its entry is how the blast is named.
//
// A sticky bomb's shot stays open on the host until the blast spends it, so a bomb that dies with no blast would hold one
// of the host's open places for good. The registry keeps what is needed to say so: whether the blast ask of the shot was
// queued, and, for a bomb whose actor is gone with no ask, the shot's number until TakeRetired hands it to the sender.
// Game thread.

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
// every entry whose actor is no longer alive, then, if the table is still full, the oldest entry that is not a sticky bomb,
// else the oldest. A sticky bomb whose entry goes while it lives is said once per loss, the first 20.
void Add(void* actor, const Info& info);

// The shot `actor` was recorded under, when it is still the actor the entry was made for (its slot alive and under the
// serial it had at Add). False for any other object, including a recycled slot's.
bool Find(void* actor, Info& out);

// Whether an entry of shot `seq` is held and its actor is still the object its slot holds. False for a shot whose actor
// died (or whose entry went), so a rocket with no blast seen is told gone.
bool IsLiveSeq(uint16_t seq);

// The blast ask of shot `seq` was queued: its bomb's death is no longer a death without a blast.
void MarkAsked(uint16_t seq);

// Live RPGs belonging to this peer, in birth order. An RPG with an outstanding blast ask has ended its flight.
using VisitRocket = void (*)(void* actor, uint16_t seq, void* context);
void VisitFlyingRpgs(VisitRocket visit, void* context);
bool WatchingRpgs();
size_t TakeRetiredRpgs(uint16_t* out, size_t cap);

// Whether a sticky bomb is held, or one's death awaits TakeRetired: the one test that costs nothing while there is none.
bool WatchingStickies();

// The shots whose sticky bomb died with no blast ask queued, at most `cap`: each is named once, and its entry leaves.
size_t TakeRetired(uint16_t* out, size_t cap);

// How many entries are held.
size_t Size();

void Clear();

}  // namespace coop::shots::registry
