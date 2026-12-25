// coop/player/away_state_selftest.cpp -- the un-gated selftest of the away clock, run once per process (shape:
// coop/player/plate_style_selftest.cpp). No engine and no window: Step on stated times.

#include "coop/player/away_state.h"

#include "ue_wrap/core/log.h"

#include <mutex>

namespace coop::away_state {
namespace {

void Run() {
    int pass = 0, total = 0;
    const auto check = [&pass, &total](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("away_state selftest FAIL: %s", what);
    };
    Clock c;
    check(!Step(c, true, 0), "away at once");
    check(!Step(c, true, kAwayAfterMs - 1), "away one ms before the time");
    check(Step(c, true, kAwayAfterMs), "not away at the time");
    check(!Step(c, false, kAwayAfterMs + 1), "still away when back");
    check(!Step(c, true, kAwayAfterMs + 2), "a break did not start the run anew");
    check(!Step(c, true, 2 * kAwayAfterMs + 1), "a break did not start the run anew, one ms before the time");
    check(Step(c, true, 2 * kAwayAfterMs + 2), "a run after a break was not counted from its own start");
    // Going from the menu to another window hands the clock an unbroken true, so the run goes on.
    Clock d;
    Step(d, true, 1000);
    Step(d, true, 2500);
    check(Step(d, true, 1000 + kAwayAfterMs), "a run that changes its cause without a break was restarted");
    if (pass == total) UE_LOGI("away_state selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("away_state selftest: %d/%d checks passed", pass, total);
}

}  // namespace

void RunSelftest() {
    static std::once_flag ran;
    std::call_once(ran, Run);
}

}  // namespace coop::away_state
