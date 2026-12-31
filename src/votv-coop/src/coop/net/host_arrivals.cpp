// coop/net/host_arrivals.cpp -- see coop/net/host_arrivals.h.

#include "coop/net/host_arrivals.h"

#include "session_lanes.h"  // co-located private header: LaneForKind

namespace coop::net {
namespace {

HostArrivals g_totals;
bool g_inBracket = false;

}  // namespace

void NoteDrained(int senderSlot, ReliableKind kind) {
    if (senderSlot != 0) return;
    const Lane lane = LaneForKind(kind);
    if (lane == Lane::High) ++g_totals.fast;
    if (lane != Lane::Default) return;
    if (kind == ReliableKind::SnapshotBegin) g_inBracket = true;
    ++g_totals.ordered;
    if (g_inBracket) ++g_totals.joinOwn;
    if (kind == ReliableKind::SnapshotComplete) g_inBracket = false;
}

HostArrivals ArrivalsFromHost() { return g_totals; }

void ResetArrivalBracket() { g_inBracket = false; }

}  // namespace coop::net
