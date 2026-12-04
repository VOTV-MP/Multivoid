// coop/shots/shot_counters.cpp -- see coop/shots/shot_counters.h.

#include "coop/shots/shot_counters.h"

#include <cstring>

namespace coop::shots {
namespace {

LaneCounters g_counters;

constexpr const char* kOther = "other";

// The reasons that get a slot of their own: the last slot of a table is "other"'s, so no reason is ever relabelled.
constexpr size_t kOwnSlots = kReasonCap - 1;

// How many of `why` the table of `n` reasons holds, compared by text.
uint64_t CountOf(const ReasonCount (&table)[kReasonCap], size_t n, const char* why) {
    for (size_t i = 0; i < n; ++i)
        if (std::strcmp(table[i].why, why) == 0) return table[i].n;
    return 0;
}

// One more of `why` in the table of `n` reasons.
void Bump(ReasonCount (&table)[kReasonCap], size_t& n, const char* why) {
    for (size_t i = 0; i < n; ++i) {
        if (std::strcmp(table[i].why, why) != 0) continue;
        ++table[i].n;
        return;
    }
    if (n < kOwnSlots) {
        table[n++] = ReasonCount{why, 1};
        return;
    }
    // Every own slot is taken: a new reason lands in the last slot, which has held nothing else.
    ReasonCount& other = table[kOwnSlots];
    other.why          = kOther;
    ++other.n;
    n = kReasonCap;
}

}  // namespace

LaneCounters GetCounters() { return g_counters; }

uint64_t RefusedFor(const LaneCounters& c, const char* why) { return CountOf(c.reasons, c.nReasons, why); }

uint64_t EntryRefusedFor(const LaneCounters& c, const char* why) { return CountOf(c.entryReasons, c.nEntryReasons, why); }

namespace detail {

LaneCounters& MutCounters() { return g_counters; }

void NoteRefusal(const char* why) {
    ++g_counters.refused;
    Bump(g_counters.reasons, g_counters.nReasons, why);
}

void NoteEntryRefusal(const char* why) {
    ++g_counters.entriesRefused;
    Bump(g_counters.entryReasons, g_counters.nEntryReasons, why);
}

void ResetCounters() { g_counters = LaneCounters{}; }

}  // namespace detail
}  // namespace coop::shots
