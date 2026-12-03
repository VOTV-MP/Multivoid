// coop/world/spill_intent_drops.h -- the spill intents lost before they were judged or sent, counted and said. See
// coop/world/spill_sync.h.
//
// A queue at its cap takes no more: the HOST's queue of a client's intents (the intent was never judged) and a CLIENT's outbox
// to the host (the spill or wipe was never asked). Each loss is counted, and said once per window with its reason.

#pragma once

#include <cstdint>

namespace coop::spill_sync {

// One intent lost for `why`; `slot` is the sender on the host, 0 on a client. Game thread.
void NoteIntentDropped(int slot, const char* why);

// Says what was noted since the last flush (once per window per reason). Game thread.
void FlushIntentDrops();

// How many intents were lost since the process began. Game thread.
uint32_t IntentsDropped();

}  // namespace coop::spill_sync
