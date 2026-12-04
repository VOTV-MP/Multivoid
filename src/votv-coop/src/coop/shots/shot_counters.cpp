// coop/shots/shot_counters.cpp -- see coop/shots/shot_counters.h.

#include "coop/shots/shot_counters.h"

#include <cstring>

namespace coop::shots {
namespace {

LaneCounters g_counters;

constexpr const char* kOther = "other";

// The reasons that get a slot of their own: the last slot of the table is "other"'s, so no reason is ever relabelled.
constexpr size_t kOwnSlots = kReasonCap - 1;

}  // namespace

LaneCounters GetCounters() { return g_counters; }

uint64_t RefusedFor(const LaneCounters& c, const char* why) {
    for (size_t i = 0; i < c.nReasons; ++i)
        if (std::strcmp(c.reasons[i].why, why) == 0) return c.reasons[i].n;
    return 0;
}

namespace detail {

LaneCounters& MutCounters() { return g_counters; }

void NoteRefusal(const char* why) {
    ++g_counters.refused;
    for (size_t i = 0; i < g_counters.nReasons; ++i) {
        if (std::strcmp(g_counters.reasons[i].why, why) != 0) continue;
        ++g_counters.reasons[i].n;
        return;
    }
    if (g_counters.nReasons < kOwnSlots) {
        g_counters.reasons[g_counters.nReasons++] = ReasonCount{why, 1};
        return;
    }
    // Every own slot is taken: a new reason lands in the last slot, which has held nothing else.
    ReasonCount& other = g_counters.reasons[kOwnSlots];
    other.why          = kOther;
    ++other.n;
    g_counters.nReasons = kReasonCap;
}

void ResetCounters() { g_counters = LaneCounters{}; }

}  // namespace detail
}  // namespace coop::shots
