// coop/commands/command_budget.h -- how many command lines the host takes from one sender: /set and /reset from a bucket
// of their own, whose burst is every co-op rule so one Apply of them passes whole, and every other line from the lines'
// bucket. The time is a parameter. One thread per instance.
#pragma once

#include "coop/net/intent_bucket.h"

#include <cstdint>
#include <string_view>

namespace coop::commands {

class Registry;

// Dev: while on, every line takes from the lines' bucket, a /set too (a drill's red arm).
void DevOneBudget(bool on);

class SenderBudget {
public:
    // One line at `nowMs`, its command found in `reg` as the dispatcher finds it. False: over the budget, nothing spent.
    bool Take(const Registry& reg, std::string_view line, uint64_t nowMs);
    // Full again, for the slot's next occupant.
    void Reset();

private:
    coop::net::IntentBucket lines_;
    coop::net::IntentBucket rules_;
};

}  // namespace coop::commands
