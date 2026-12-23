// coop/content_budget/content_budget.h -- the host's egress bound for custom content: the one account that every sender of
// such content charges (an object's drawing, a file asked for by its hash).
//
// Together they may send at most a FRACTION of what the host's links measurably deliver, less their own bytes of the last
// two seconds (so the bound does not feed on itself), floored so a quiet session can start. The fraction is HALF, except
// while any joiner's Save streams: then ONE SIXTH, so a Save keeps five sixths of the link and takes 1.2 times as long at
// most (principle 8). Game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::content_budget {

// One thing whose sends are spaced. `family` is a drawing's content kind number, or kFileFamily plus a file's kind (and
// then `key` is the first 8 bytes of the file's id).
struct ItemKey {
    uint16_t family = 0;
    uint64_t key = 0;
    bool operator==(const ItemKey& o) const { return family == o.family && key == o.key; }
};
struct ItemKeyHash {
    size_t operator()(const ItemKey& k) const {
        return static_cast<size_t>(k.key * 0x9E3779B97F4A7C15ull) ^ (static_cast<size_t>(k.family) << 48);
    }
};
inline constexpr uint16_t kFileFamily = 0x100;

// The fraction of the links' delivery: half, or one sixth while a joiner's Save streams.
inline constexpr int64_t kIdleDivisor = 2;
inline constexpr int64_t kSaveStreamingDivisor = 6;
int64_t CapBps(int64_t goodputSumBps, bool saveStreaming);
// The floor under it, in the same proportion: a quiet session can start, and a Save in flight is not handed over to it.
int64_t FloorBps(bool saveStreaming);

// The session whose links are measured; null is no measured delivery (the floor alone). Set where the content lane gets its own.
void SetSession(coop::net::Session* session);
// The content drill's red (never set in play): the account lets everything through.
void SetOff(bool off);

// The bound, bytes a second: CapBps of what the host's links deliver together, less the account's own bytes of the last two
// seconds, floored so a quiet session can start.
int64_t Bps(uint64_t nowMs);
// A source slot's hold: until when its share is spoken for, and how many charges it has taken.
struct SlotHold {
    uint64_t untilMs = 0;
    uint32_t charges = 0;
};
// Pure. A charge that holds the slot `holdMs` more; returns the charge's number on the slot.
uint32_t ChargeSlot(SlotHold& hold, uint64_t nowMs, uint64_t holdMs);
// Pure. The stream of charge `charge`, started at `startMs`, was delivered at `endMs`: it measured the link itself, so the
// slot is held no later than `startMs` plus four times what it took (a quarter of the link) and never later than the hold
// already set. Nothing changes once a later charge stands on the slot.
void ReleaseSlot(SlotHold& hold, uint32_t charge, uint64_t startMs, uint64_t endMs);

// Whether `bytes` of the item, from author `src`, may start now; and the charge once they have, whose number on the slot
// Spend returns. A send to one peer alone (a repair, an answered ask) does not mark the item busy: the item's other peers
// do not wait behind it.
bool Allows(uint64_t nowMs, ItemKey item, int src, size_t bytes);
uint32_t Spend(uint64_t nowMs, ItemKey item, int src, size_t bytes, bool markItem);
// A stream whose end can be timed, one peer's: ReleaseSlot on that slot.
void Delivered(int src, uint32_t charge, uint64_t startMs, uint64_t endMs);
// The least gap between two fan-outs of an item of `bytes` to `peers` peers.
uint64_t FanoutIntervalMs(uint64_t nowMs, size_t bytes, int peers);
void Clear();

// The boot selftest's cases of the fractions and of a slot's hold; `check(passed, what)` per case.
void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace coop::content_budget
