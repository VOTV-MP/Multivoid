// coop/net/bulk/bulk_share.cpp -- see coop/net/bulk/bulk_share.h.

#include "coop/net/bulk/bulk_share.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <algorithm>

namespace coop::net::bulk {
namespace {

// The most a held connection may send at once: a quarter second of its share, and never less than one chunk, since a
// bucket smaller than a chunk would hold the stream for good.
constexpr double kBurstSeconds = 0.25;
constexpr double kChunkWireBytes = static_cast<double>(sizeof(BulkChunkHeader) + kBulkChunkBytes);

}  // namespace

bool Share::Allows(TypeId type, uint32_t connection, bool saving, int64_t goodputBps, size_t payloadBytes, uint64_t nowMs) {
    if (!Holds(type) || !saving) return true;
    // The content drill's red (never set in play): a Save elsewhere holds no Picture stream to its share.
    static const bool shareOff = coop::config::ResolveFlag(coop::config_registry::rows::bulk_share_off);
    if (shareOff) return true;
    const double rate = static_cast<double>(goodputBps > 0 ? goodputBps : kShareFloorBps) * kPictureShareOfDelivery;
    const double burst = std::max(rate * kBurstSeconds, kChunkWireBytes);
    Bucket& b = buckets_[connection];
    if (!b.primed) {
        b.tokens = burst;
        b.primed = true;
    } else if (nowMs > b.lastMs) {
        b.tokens = std::min(burst, b.tokens + rate * static_cast<double>(nowMs - b.lastMs) / 1000.0);
    }
    b.lastMs = nowMs;
    return b.tokens >= static_cast<double>(payloadBytes);
}

void Share::Spend(uint32_t connection, size_t payloadBytes) {
    auto it = buckets_.find(connection);
    if (it != buckets_.end()) it->second.tokens -= static_cast<double>(payloadBytes);
}

void Share::Forget(uint32_t connection) { buckets_.erase(connection); }

}  // namespace coop::net::bulk
