// coop/world/spill_intent_drops.cpp -- see coop/world/spill_intent_drops.h.

#include "coop/world/spill_intent_drops.h"

#include "coop/net/refusal_tally.h"

namespace coop::spill_sync {
namespace {

uint32_t g_dropped = 0;
coop::net::RefusalTally g_tally{"spill"};

}  // namespace

void NoteIntentDropped(int slot, const char* why) {
    ++g_dropped;
    g_tally.Note(static_cast<uint8_t>(slot), why, coop::net::RefusalTally::Clock::now());
}

void FlushIntentDrops() { g_tally.Flush(coop::net::RefusalTally::Clock::now()); }

uint32_t IntentsDropped() { return g_dropped; }

}  // namespace coop::spill_sync
