// coop/net/beat_gap_selftest.cpp -- the un-gated truth table of BeatGap, run once per process (shape:
// coop/interactables/atv_seat_rows_selftest.cpp). No rig run times the heartbeat's asked beats against their bound, so it
// is asserted here from given times, with no clock.

#include "coop/net/beat_gap.h"

#include "ue_wrap/core/log.h"

#include <chrono>
#include <cstddef>
#include <vector>

namespace coop::net {
namespace {

bool RunChecks() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("beat_gap selftest FAIL: %s", what);
    };
    auto at = [](int ms) { return BeatGap::Time{} + std::chrono::milliseconds(1000000 + ms); };

    BeatGap gap;
    check(gap.Ready(at(0)), "the first goes at once");
    gap.Took(at(0));
    check(gap.Ready(at(100)), "the second goes at once");
    gap.Took(at(100));
    check(!gap.Ready(at(200)), "the third is held");
    check(!gap.Ready(at(4999)), "it is held until the first of the two is 5 s old");
    check(gap.Ready(at(5000)), "it goes when the first of the two is 5 s old");

    // Twenty asks 700 ms apart, each sent when the gap is ready for it.
    BeatGap row;
    std::vector<int> went;
    for (int i = 0; i < 20; ++i) {
        if (!row.Ready(at(i * 700))) continue;
        row.Took(at(i * 700));
        went.push_back(i * 700);
    }
    bool bounded = true;
    for (size_t i = 2; i < went.size(); ++i)
        if (went[i] - went[i - 2] < 5000) bounded = false;
    check(bounded, "no 5 s of the row holds more than two beats");
    check(went.size() == 6, "the row of twenty asks sends six beats");

    if (pass == total) {
        UE_LOGI("beat_gap selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("beat_gap selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace

bool RunBeatGapSelftest() {
    static const bool s_passed = RunChecks();
    return s_passed;
}

}  // namespace coop::net
