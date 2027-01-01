// coop/dev/echo_drill_detail.h -- co-located private header of the echo drill (coop/dev/echo_drill.h).

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace coop::dev::echo_drill::detail {

// The first half of the speech file and the second, each at -20 dBFS. A reader takes them round and round.
struct Clips {
    std::vector<int16_t> played;  // clip F: what the speakers play
    std::vector<int16_t> voice;   // clip N: the player's own voice
};

// Part A's end. The other fields are written before `done` is set, and not after.
struct FilterRun {
    std::atomic<bool> done{false};
    bool invalid = false;
    bool pass = false;
    char what[320] = {};
};

// Part A, started on a thread of its own, which keeps both arguments alive.
std::shared_ptr<FilterRun> StartFilterRun(std::shared_ptr<const Clips> clips);

// `[ECHO-DRILL]` log lines, from either thread.
void Info(const char* fmt, ...);

}  // namespace coop::dev::echo_drill::detail
