// coop/moderation/host_notice_core.h -- the count behind the host's notices: how often one player did one kind of thing
// inside a window. Engine-free.
//
// A row names a kind, its limit and its window. A count is kept per slot and row: it says true when the limit is reached
// inside the window, and then nothing more for that slot and row until a whole window has passed since that telling.
// Fixed arrays, no allocation.

#pragma once

#include "coop/player/slot_count.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>

namespace coop::moderation::host_notice {

enum class Kind : uint8_t { Nests };  // the order of kRows

inline constexpr int kMostLimit = 20;  // no row's limit is above this

struct Row {
    Kind     kind;
    int      limit;     // 1 to kMostLimit
    uint64_t windowMs;
};

inline constexpr Row kRows[] = {{Kind::Nests, 20, 10 * 60 * 1000}};

inline constexpr const Row& RowOf(Kind kind) { return kRows[static_cast<size_t>(kind)]; }

class Counter {
public:
    // Counts one of `kind` by `slot` at `nowMs`. True when the limit now stands inside the window and this slot and row
    // were told of nothing in the window before; `n` is how many stand inside it, at most the limit.
    bool Count(int slot, Kind kind, uint64_t nowMs, int& n);
    // Drops everything held of `slot`.
    void Clear(int slot);

private:
    // The times of the newest `limit` counts, as a ring.
    struct Tally {
        std::array<uint64_t, kMostLimit> atMs{};
        int      held = 0;
        int      next = 0;
        uint64_t toldMs = 0;
        bool     told = false;
    };
    std::array<std::array<Tally, std::size(kRows)>, coop::players::kMaxPeers> tallies_{};
};

// The boot selftest of the count, once a process: logs `host_notice selftest: ALL PASS (N checks)`, or one
// `host_notice selftest FAIL: <case>` per failure.
bool RunSelftest();

}  // namespace coop::moderation::host_notice
