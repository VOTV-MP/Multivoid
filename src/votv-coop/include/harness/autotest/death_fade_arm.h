// harness/autotest/death_fade_arm.h -- the death drill's picture arm (D19, the session run): after the revive the
// picture comes up out of black. The fade's amount cannot be read, so a thread of the arm's own (nothing on the game
// thread) waits for the revive and takes the window's pixels about every 100 ms for 3.5 s: each sample's mean
// brightness without the picture's outer tenth, and the times before and after its capture, ms after the revive.
// FINAL is the mean of the samples after 2.5 s, FLOOR the darkest one, and levels are shares of the range between.
//   PASS          all of: a sample done by 400 ms is under 35%; two samples within 400..1300 ms lie in 15%..90%, the
//                 later brighter by 10% or more; none after 1800 ms is under 70%.
//   FAIL          anything else, and a range under a third of FINAL (the picture was never dark).
//   INCONCLUSIVE  FINAL under 6 of 255 (too dark to judge), no revive, no sample done by 400 ms, or none after 2.5 s.
// A stale black frame followed by a full picture has no two rising middle samples, so the red (death_fade_red=on)
// fails there. A FAIL ends the drill at once; an INCONCLUSIVE keeps it from saying PASS. Pictures death-fade-before,
// -0300, -0900 and -2500 go to the screenshots folder.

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

    // Once the arm has said FAIL: add it to the drill's counts, say the drill's VERDICT and DONE lines, and answer
    // true, on which the drill returns. False otherwise.
    bool EndedByFailure(int& pass, int& fail);

    // End the watch and add the verdict to the drill's counts. True when the arm ran and could not judge, which adds to
    // neither and must keep the drill from saying PASS. No-op without Start.
    bool Finish(int& pass, int& fail);

private:
    enum class Result { Inconclusive, Pass, Fail };

    void Run();
    void Join();

    std::thread thread_;
    std::atomic<bool> stop_{false};  // the drill is done watching: a revive not seen by now is not coming
    std::atomic<Result> result_{Result::Inconclusive};  // the thread's answer, stored after its line is said
};

}  // namespace harness::autotest
