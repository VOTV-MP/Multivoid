// coop/dev/director/stuck_watch.h -- the director's watchdog on a walk that is going nowhere. The walk's own stuck
// handler (proc_walkgrab.cpp) counts a few centimetres a tick as progress, so a walker shoving a box can grind for
// minutes. This watches the route left to walk instead: a walker whose route has not shortened by a metre in 8 s is
// STUCK. GotoProcess says so once (`director: STUCK <s> s at (x,y,z) on leg <n> for <why>`) and puts the walker, with
// the game's own teleport, on a checked stand (stand_check.h) further along its route; a second STUCK ends the walk.
// The window is wall time and the route is measured twice a second, never per tick. Dev only; game thread.

#pragma once

#include "coop/dev/director/director.h"
#include "ue_wrap/core/types.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::director {

// The metres of route a walker has left: from `pos` along `waypoints` from index `wp`, then straight on from the
// last to `goal` (a partial route ends short of it).
float RouteLeftCm(const ue_wrap::FVector& pos, const std::vector<ue_wrap::FVector>& waypoints, size_t wp,
                  const ue_wrap::FVector& goal);

// The first checked stand (stand_check.h) along the route from `pos` through `waypoints` (from `wp`), tried every 2 m of
// route from 3 m on to the route's end, however far that is; then the goal's near stand (goal_stand.h); last, the ring
// about the goal at its reach less 40 cm (at least 120 cm), the bearing facing the walker first, from which the walk
// is within reach at once. The goal's own point is never a candidate: it is often a solid thing (the ATV). False when
// none passes: `*tried` then names each of the first six refused route points, with where it was and why, and the
// refusal of the near stand and of the ring.
bool StandAhead(void* walker, const ue_wrap::FVector& pos, const std::vector<ue_wrap::FVector>& waypoints, size_t wp,
                const ue_wrap::FVector& goal, float reachCm, ue_wrap::FVector* out, std::string* tried);

// What a STUCK came to: the walker was put on a stand further along (the caller asks its route again from there), the
// walk was ended (`goal.failed` and `failReason` set), it is a carry, which keeps its prop and grinds on, or the first
// hop was switched off by dev.director_stuck_hop_off (the walk goes on, and a second STUCK ends it).
enum class StuckAnswer { Hopped, Ended, Carry, Skipped };

// The answer to a STUCK of `seconds` on leg `leg` of the walk `goal`: says it once (`director: STUCK <s> s at (x,y,z) on
// leg <n> for <why>`), then hops the walker, by the game's own teleport, onto the checked stand StandAhead finds along
// `waypoints` from `wp`. `hits` counts the STUCKs of this walk: the second ends it, as does a route with no stand, or a
// teleport that does not land. A carry (`carry`) is told and never moved: the teleport would drop what it holds.
StuckAnswer HopPastStuck(DirectorGoal& goal, void* walker, const ue_wrap::FVector& pos, int leg, int hits, bool carry,
                         float seconds, const std::vector<ue_wrap::FVector>& waypoints, size_t wp);

class StuckWatch {
public:
    static constexpr int64_t kStuckMs   = 8000;   // no progress for this long is STUCK
    static constexpr float   kProgressCm = 100.f;  // the route left must shorten by this to count as progress
    static constexpr int64_t kSampleMs  = 500;    // the route is measured this often
    static constexpr int64_t kGapMs     = 1500;   // a gap between ticks this long was no walking (a hand being cleared)

    // One call per walking tick. `left` is called, for the route left in cm, only when a sample is due. Returns the
    // seconds the walker has gone without progress when that reaches kStuckMs (the window then starts again), else 0.
    template <class F>
    float Tick(F&& left) {
        const int64_t now = Now();
        if (lastTickMs_ == 0 || now - lastTickMs_ > kGapMs) Restart(now);
        lastTickMs_ = now;
        if (now - lastSampleMs_ < kSampleMs) return 0.f;
        lastSampleMs_ = now;
        const float cm = left();
        if (cm < bestCm_ - kProgressCm) { bestCm_ = cm; sinceMs_ = now; return 0.f; }
        if (now - sinceMs_ < kStuckMs) return 0.f;
        const float seconds = static_cast<float>(now - sinceMs_) / 1000.f;
        Restart(now);
        return seconds;
    }

    // The walker stands on purpose (knocked down, a way round being searched): the window starts again.
    void Pause() { Restart(Now()); }

private:
    static int64_t Now() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }
    void Restart(int64_t now) { bestCm_ = 1e30f; sinceMs_ = now; lastSampleMs_ = 0; }

    float   bestCm_ = 1e30f;   // the shortest route left seen in this window
    int64_t sinceMs_ = 0;      // when it was last beaten by kProgressCm
    int64_t lastSampleMs_ = 0;
    int64_t lastTickMs_ = 0;
};

}  // namespace coop::director
