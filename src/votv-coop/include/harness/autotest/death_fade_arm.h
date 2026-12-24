// harness/autotest/death_fade_arm.h -- the death drill's picture arm (D19, the session run): after the revive the
// picture comes up out of black. The camera fade's own amount cannot be read, so the arm measures the game window.
//
// A thread of the arm's own waits for the revive (its protection window opening), then takes the window's pixels about
// every 100 ms for 3.5 s and keeps each sample's mean brightness without the picture's outer tenth; nothing of it runs
// on the game thread, and the drill's own waits go on as they were. With FINAL the mean of the samples after 2.5 s:
//   PASS         the first sample, within 400 ms of the revive, is under 35% of FINAL; one between 500 and 1100 ms
//                lies between 15% and 90% of it; none after 1.8 s is under 70% of it;
//   FAIL         anything else;
//   INCONCLUSIVE FINAL under 6 of 255 (the place is too dark to judge), or no revive or no sample was seen.
// The verdict is said when the last sample is in. Pictures death-fade-before, -0300, -0900 and -2500 go to the
// screenshots folder. The red is death_fade_red=on, which must fail the first condition.

#pragma once

#include <atomic>
#include <thread>

namespace harness::autotest {

class DeathFadeArm {
public:
    DeathFadeArm() = default;
    ~DeathFadeArm() { Join(); }
    DeathFadeArm(const DeathFadeArm&) = delete;
    DeathFadeArm& operator=(const DeathFadeArm&) = delete;

    // Start watching for the revive; before the lethal hit.
    void Start();

    // The picture before the revive, on the caller's thread, when the black screen is up. No-op without Start.
    void ShootBeforeRevive();

    // End the watch and add the verdict to the drill's counts; an INCONCLUSIVE one adds to neither. No-op without
    // Start.
    void Finish(int& pass, int& fail);

private:
    enum class Result { Inconclusive, Pass, Fail };

    void Run();
    void Join();

    std::thread thread_;
    std::atomic<bool> stop_{false};  // the drill is done watching: a revive not seen by now is not coming
    Result result_ = Result::Inconclusive;  // written by the thread, read after it is joined
};

}  // namespace harness::autotest
