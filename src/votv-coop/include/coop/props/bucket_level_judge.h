// coop/props/bucket_level_judge.h -- the host judges the water level a client's carried bucket holds (BucketLevelAsk).
//
// A rise is judged by the game's own fill rule on the host's copy: upright, in a water volume, up to that water's surface
// less its bottom point, inside its maxHeight, and the sender's body within reach. A fall is granted to who moves the
// bucket, the sender holding or pushing it, down to empty; it owes the sender the blobs of the pour (coop/props/bucket_pour).
// Every ask that is read is answered to its sender with the host's row flagged kBucketAnswer. Game thread.

#pragma once

#include <cstdint>

namespace coop::bucket_level_judge {

// HOST (coop/dispatch/event_dispatch_prop_drive): slot `senderSlot`'s copy of bucket `eid` holds `level`.
void OnAsk(int senderSlot, uint32_t eid, float level);

// Session end: the counts are said and the budgets refilled.
void OnDisconnect();

}  // namespace coop::bucket_level_judge
