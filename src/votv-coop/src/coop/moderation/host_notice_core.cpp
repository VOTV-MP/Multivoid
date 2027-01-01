// coop/moderation/host_notice_core.cpp -- see coop/moderation/host_notice_core.h.

#include "coop/moderation/host_notice_core.h"

namespace coop::moderation::host_notice {

bool Counter::Count(int slot, Kind kind, uint64_t nowMs, int& n) {
    n = 0;
    if (slot < 0 || slot >= coop::players::kMaxPeers) return false;
    const Row& row = RowOf(kind);
    Tally& t = tallies_[static_cast<size_t>(slot)][static_cast<size_t>(kind)];
    t.atMs[static_cast<size_t>(t.next)] = nowMs;
    t.next = (t.next + 1) % row.limit;
    if (t.held < row.limit) ++t.held;
    for (int i = 0; i < t.held; ++i)
        if (nowMs - t.atMs[static_cast<size_t>(i)] < row.windowMs) ++n;
    if (n < row.limit) return false;
    if (t.told && nowMs - t.toldMs < row.windowMs) return false;
    t.told = true;
    t.toldMs = nowMs;
    return true;
}

void Counter::Clear(int slot) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    tallies_[static_cast<size_t>(slot)] = {};
}

}  // namespace coop::moderation::host_notice
