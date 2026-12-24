// coop/net/beat_gap.h -- the bound on the lobby heartbeat's asked beats (coop/net/lobby_announcer): at most two in any 5 s.
// Two, so the beat a new lobby asks for and the one its session's start asks for both go at once, while a switch flipped
// without end costs no more than two. The times are the caller's; one thread per instance (the heartbeat thread).

#pragma once

#include <chrono>

namespace coop::net {

class BeatGap {
public:
    using Time = std::chrono::steady_clock::time_point;
    static constexpr std::chrono::seconds kSpan{5};

    // True while fewer than two asked beats went in the 5 s before `now`: the older of the last two decides.
    bool Ready(Time now) const { return taken_ < 2 || now - older_ >= kSpan; }

    // An asked beat goes at `now`.
    void Took(Time now) {
        older_ = newer_;
        newer_ = now;
        if (taken_ < 2) ++taken_;
    }

private:
    Time older_{};
    Time newer_{};
    int taken_ = 0;  // how many of the two times hold a beat
};

// BeatGap's truth table on given times (beat_gap_selftest.cpp), run on the first call and kept: a later call returns the
// first answer and logs nothing. Any thread; true when every check passed.
bool RunBeatGapSelftest();

}  // namespace coop::net
