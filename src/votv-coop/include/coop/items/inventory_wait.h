// coop/items/inventory_wait.h -- the two bounds of a joiner's wait for its stored inventory, side by side. The joiner
// gives up the join after a silence; the host, when the stored file or the loaded save's set cannot be reached, or an old
// file cannot be copied, stops waiting and hands out the starter kit well inside that silence.

#pragma once

#include <chrono>

namespace coop::inventory_wait {

// The joiner (harness/world_boot): this long with no new byte of the profile and the join fails.
inline constexpr std::chrono::seconds kJoinerSilence{20};

// The host (coop/items/player_inventory_sync): this long unable to read or copy a joiner's profile, and they are held back.
inline constexpr std::chrono::seconds kHostOpenBound{10};

static_assert(2 * kHostOpenBound <= kJoinerSilence, "the host has to decide well inside the joiner's patience");

// One joiner's wait on a profile that cannot be read or copied, on a clock the caller hands in. Game thread.
class OpenWait {
public:
    using Clock = std::chrono::steady_clock;

    bool Started() const { return since_ != Clock::time_point{}; }

    // The profile cannot be had at `now`. True once it could not for the host's bound.
    bool Over(Clock::time_point now) {
        if (!Started()) since_ = now;
        return now - since_ >= kHostOpenBound;
    }

    void Clear() { since_ = {}; }

private:
    Clock::time_point since_{};
};

}  // namespace coop::inventory_wait
