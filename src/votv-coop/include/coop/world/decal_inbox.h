// coop/world/decal_inbox.h -- a client's one ordered inbox of the decal world: the host's spill words, and the grime messages that
// belong behind them (a decal's bind, its changes, the drain-done).
//
// The host sends a decal's word, then its bind, then its changes, on one ordered stream. The receivers push each into this inbox
// in arrival order, and the spill tick applies the inbox in that order (coop/world/spill_sync): a word is made, claimed or
// refused whole within its tick, so a bind is applied after its own word's make or claim, and a change after its bind.
// The words keep a cap sized for a joiner's whole replay; the grime entries have their own count in the same vector, sized for a
// joiner's whole drain and a client frame hitch. A message past its cap is dropped at the door, counted and said once per window
// (coop/net/refusal_tally.h); a dropped grime message also says the grime lane has diverged (coop/interactables/grime_decal_client).
// Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::decal_inbox {

struct Entry {
    enum class Kind : uint8_t { Word, Change, Bind, Done } kind = Kind::Word;
    coop::net::SpillPayload word{};
    coop::net::GrimeChange change{};
    coop::net::DecalBindPayload bind{};
    coop::net::DecalDrainDonePayload done{};
};

// The receivers: a host word, and the grime lane's three host messages (each after its receive boundary). False when the message
// was dropped past its cap.
bool PushWord(const coop::net::SpillPayload& word);
bool PushChange(const coop::net::GrimeChange& change);
bool PushBind(const coop::net::DecalBindPayload& bind);
bool PushDone(const coop::net::DecalDrainDonePayload& done);

// The entries that arrived since the last Take, in arrival order, and the inbox is empty after. The vector is valid until the next
// Take; both buffers are reserved once, so a tick does not regrow them. The spill tick calls it. Game thread.
const std::vector<Entry>& Take();

// Messages dropped past a cap since the process began (words and grime messages).
uint32_t Dropped();

// Closes the drop tally's window; called every spill tick.
void Flush();

// Forgets what has not been taken (the last client left, or the session ended).
void Clear();

}  // namespace coop::decal_inbox
