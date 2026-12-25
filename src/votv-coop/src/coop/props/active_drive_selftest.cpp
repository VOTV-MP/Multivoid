// coop/props/active_drive_selftest.cpp -- the boot selftest of the slide; see coop/props/active_drive.h.

#include "coop/props/active_drive.h"

#include "ue_wrap/core/log.h"

namespace coop::active_drive {

namespace {

using Rot = ue_wrap::FRotator;

bool SameAxes(const Rot& a, const Rot& b) { return a.Pitch == b.Pitch && a.Yaw == b.Yaw && a.Roll == b.Roll; }

// A prop carried along X, `stepCm` a pose, its poses arriving `gapAfter(n)` ms after pose n, shown on every 4 ms frame
// for `forMs`. `judge(poses sent, now, shown, shown the frame before)` reads each frame.
template <class Gap, class Judge>
void Carry(uint64_t forMs, float stepCm, Gap gapAfter, Judge judge) {
    ActiveDrive d;
    uint64_t arrival = 1000;
    int sent = 0;
    float last = 0.f;
    for (uint64_t now = 1000; now < 1000 + forMs; now += 4) {
        while (arrival <= now) {
            AddPose(d, arrival, {stepCm * static_cast<float>(sent), 0.f, 0.f}, {});
            arrival += gapAfter(sent);
            ++sent;
        }
        const float x = ShowAt(d, now).loc.X;
        judge(sent, now, x, last);
        last = x;
    }
}

// A pose every `gap` ms at 200 cm/s: after `poses` of them no frame stands or steps back.
bool SlowStreamSettles(uint64_t gap, int poses) {
    bool moves = true;
    Carry(gap * 60, 0.2f * static_cast<float>(gap), [gap](int) { return gap; },
          [&](int sent, uint64_t, float x, float last) { if (sent > poses) moves = moves && x > last; });
    return moves;
}

}  // namespace

bool RunSlideSelftest() {
    int pass = 0, total = 0;
    auto ok = [&](bool cond, const char* what) {
        ++total;
        if (cond) ++pass;
        else UE_LOGE("active_drive selftest: FAIL -- %s", what);
    };
    // 60 a second on the average, 17, 33, 17 and 0 ms apart in turn.
    bool forward = true;
    Carry(1000, 200.f / 60.f,
          [](int i) { constexpr uint64_t kGaps[4] = {17, 33, 17, 0}; return kGaps[i % 4]; },
          [&](int, uint64_t now, float x, float last) { if (now >= 1100) forward = forward && x > last; });
    ok(forward, "a steady carry with uneven arrivals stood or stepped back");
    ok(SlowStreamSettles(50, 8), "a pose every 50 ms still stood or stepped back after 8 poses");
    ok(SlowStreamSettles(100, 24), "a pose every 100 ms still stood or stepped back after 24 poses");
    // The delay grows as a stream slows, and the shown moment does not go back with it.
    bool onward = true;
    Carry(3000, 200.f / 60.f, [](int i) { return uint64_t{i < 30 ? 16u : 50u}; },
          [&](int, uint64_t, float x, float last) { onward = onward && x >= last; });
    ok(onward, "a stream that slowed from 16 to 50 ms stepped back");
    // A pose 400 ms after the one before: a stop, so the delay stays, and the copy goes from where it rests over it.
    ActiveDrive gap;
    AddPose(gap, 1000, {0.f, 0.f, 0.f}, {});
    AddPose(gap, 1400, {10.f, 0.f, 0.f}, {});
    const bool sameDelay = SlideDelayMs(gap) == 35u;
    const float atArrival = ShowAt(gap, 1400).loc.X, halfway = ShowAt(gap, 1417).loc.X;
    ok(sameDelay && atArrival == 0.f && halfway > 4.f && halfway < 6.f && ShowAt(gap, 1435).loc.X == 10.f,
       "a pose after a stop was not slid to over the delay");
    const PoseSample stopped = ShowAt(gap, 5000);
    ok(stopped.loc.X == 10.f && SameAxes(stopped.rot, Rot{}), "a stopped stream was not held at its newest pose");
    // More poses than the ring keeps: before the oldest kept is the oldest, at the newest one's moment the newest.
    ActiveDrive full;
    for (int i = 0; i < kSlidePoses + 2; ++i)
        AddPose(full, 2000 + 10u * i, {static_cast<float>(i), 0.f, 0.f}, {0.f, static_cast<float>(i), 0.f});
    const PoseSample early = SampleRing(full.ring, 2000), late = SampleRing(full.ring, 2000 + 10u * (kSlidePoses + 1));
    ok(full.ring.count == kSlidePoses && early.loc.X == 2.f && early.rot.Yaw == 2.f &&
       late.loc.X == kSlidePoses + 1 && late.rot.Yaw == kSlidePoses + 1, "an end of the ring is not its own pose");
    // Pitch 89 and pitch 91, the second written as 89 with yaw and roll turned by 180: two degrees apart, while a
    // blend axis by axis passes half a turn away from both.
    const Rot under{89.f, 0.f, 0.f}, over{89.f, 180.f, -180.f};
    bool between = true;
    for (int i = 1; i < 10; ++i) {
        const Rot at = TurnAt(under, over, static_cast<float>(i) / 10.f);
        between = between && E::RotatorAngleDeg(at, under) < 2.05f && E::RotatorAngleDeg(at, over) < 2.05f;
    }
    ok(between, "the turn from pitch 89 to 91 left the two degrees between them");
    const Rot across = TurnAt(Rot{0.f, 179.f, 0.f}, Rot{0.f, -179.f, 0.f}, 0.5f);
    ok(E::RotatorAngleDeg(across, Rot{0.f, 180.f, 0.f}) < 0.1f, "yaw 179 to -179 did not go through 180");
    ok(SameAxes(TurnAt(under, over, 0.f), under) && SameAxes(TurnAt(under, over, 1.f), over),
       "an end of the turn is not the pose's own rotator");
    // The write gate: one orientation at pitch 90 written two ways is nothing to write, a small real turn is.
    const ue_wrap::FVector here{1.f, 2.f, 3.f};
    ok(WithinLerpEps(here, Rot{90.f, 30.f, 10.f}, here, Rot{90.f, 50.f, 30.f}), "one orientation at pitch 90 read as a turn");
    ok(!WithinLerpEps(here, Rot{0.f, 0.2f, 0.f}, here, Rot{}), "a 0.2 degree turn read as none");
    // The conversions the slide turns by: each axis alone gives its known quaternion, and an orientation comes back as
    // itself, at the poles too, where its yaw and roll are not unique.
    const auto isQuat = [](const Rot& r, float x, float y, float z, float w) {
        float q[4];
        E::RotatorToQuat(r.Pitch, r.Yaw, r.Roll, q[0], q[1], q[2], q[3]);
        const auto near = [](float a, float b) { return a - b < 1e-5f && b - a < 1e-5f; };
        return near(q[0], x) && near(q[1], y) && near(q[2], z) && near(q[3], w);
    };
    constexpr float kHalf = 0.70710678f;  // the sine and the cosine of half a right angle
    ok(isQuat({0.f, 90.f, 0.f}, 0.f, 0.f, kHalf, kHalf) && isQuat({90.f, 0.f, 0.f}, 0.f, -kHalf, 0.f, kHalf) &&
           isQuat({0.f, 0.f, 90.f}, -kHalf, 0.f, 0.f, kHalf), "a right angle about one axis gave another quaternion");
    ok(isQuat({10.f, 20.f, 30.f}, -0.2392983f, -0.1276794f, 0.1448781f, 0.9515485f), "pitch 10 yaw 20 roll 30 gave another quaternion");
    bool same = true;
    for (const Rot& r : {Rot{10.f, 20.f, 30.f}, Rot{-70.f, 170.f, -150.f}, Rot{90.f, 40.f, 10.f}, Rot{-90.f, 40.f, 10.f},
                         Rot{89.99f, -120.f, 75.f}}) {
        float q[4];
        E::RotatorToQuat(r.Pitch, r.Yaw, r.Roll, q[0], q[1], q[2], q[3]);
        same = same && E::RotatorAngleDeg(r, E::QuatToRotator(q[0], q[1], q[2], q[3])) < 0.05f;
    }
    ok(same, "an orientation did not come back from its quaternion");
    // An axis is brought to its one name: the end of the range is 180, from either side.
    using ue_wrap::NormalizeAxis;
    ok(NormalizeAxis(-180.f) == 180.f && NormalizeAxis(180.f) == 180.f && NormalizeAxis(350.f) == -10.f &&
           NormalizeAxis(-725.f) == -5.f, "an axis did not wrap into its range");
    if (pass == total) UE_LOGI("active_drive selftest: %d of %d passed", pass, total);
    return pass == total;
}

}  // namespace coop::active_drive
