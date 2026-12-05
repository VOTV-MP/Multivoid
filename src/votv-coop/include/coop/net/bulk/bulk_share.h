// coop/net/bulk/bulk_share.h -- the Save's share of the host's uplink. While a Save streams to a joiner, the Picture
// streams of the OTHER connections are held to a share of what each of those links measurably delivers, so a board's
// fan-out never takes the world's bytes from the joiner (principle 8: the lane that can compete with a joiner's Save
// carries this with it). The Picture chunks of the joiner's own connection are not held: they queue behind the Save on
// the connection's priority (bulk_send.h). Game thread, like the sender that owns one.
//
// Source's per-type rate cap on custom files is the precedent for a share per content type
// (reference/source-sdk-2013/src/public/const.h:98-100); the measure that sets the share is the drill's, not a guess.

#pragma once

#include "coop/net/bulk/bulk_types.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace coop::net::bulk {

// The share of a link's measured delivery a Picture stream may take while a Save streams elsewhere.
// PROVISIONAL: 0.5 until the share leg of the 2a drill measures the smallest share that keeps a join within 20% of
// the join alone (the sheet's section 7); then this number is replaced by that one, beside its measurement.
inline constexpr double kPictureShareOfDelivery = 0.5;

// The delivery assumed for a link that has measured none yet: the thinnest link the transport is measured on.
inline constexpr int64_t kShareFloorBps = 256 * 1024;

class Share {
public:
    // Whether a chunk of `payloadBytes` of a stream of `type` for `connection` may be handed over now. `saving`: a Save is
    // streaming to another connection (the sender's own fact). A type other than the Picture, or no Save elsewhere, is
    // never held. `goodputBps` is the link's measured delivery (0 when none). Read before the send and paid by Spend
    // after the transport took it, so a refusal costs the share nothing.
    bool Allows(TypeId type, uint32_t connection, bool saving, int64_t goodputBps, size_t payloadBytes, uint64_t nowMs);
    void Spend(uint32_t connection, size_t payloadBytes);
    // A connection is gone.
    void Forget(uint32_t connection);

    // Whether the share applies to `type` at all.
    static bool Holds(TypeId type) { return type == kTypePicture; }

private:
    struct Bucket {
        double   tokens = 0.0;
        uint64_t lastMs = 0;
        bool     primed = false;
    };
    std::unordered_map<uint32_t, Bucket> buckets_;
};

}  // namespace coop::net::bulk
