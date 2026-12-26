// coop/player/far_double_watch.cpp -- see coop/player/far_double_watch.h.

#include "coop/player/far_double_watch.h"

#include "ue_wrap/core/log.h"

namespace coop::far_double {
namespace {

constexpr float kNearMiddleDeg = 30.f, kStraightDeg = 14.f;
constexpr float kHiddenS = 0.3f;        // so long out of view is not a blink of the check
constexpr float kInViewMostS = 30.f;    // at the edge of the picture all this time: it goes too
constexpr float kUnseenMostS = 150.f;

}  // namespace

Watch::Verdict Watch::Step(float dt, bool visible, float offDeg) {
    ageS += dt;
    if (visible) {
        hiddenS = 0.f;
        inViewS += dt;
        if (offDeg <= kNearMiddleDeg) seenS += dt;
        heldS = offDeg <= kStraightDeg ? heldS + dt : 0.f;
        return heldS >= holdS || inViewS >= kInViewMostS ? Verdict::Goes : Verdict::Stays;
    }
    hiddenS += dt;
    heldS = 0.f;
    inViewS = 0.f;
    if (hiddenS < kHiddenS) return Verdict::Stays;
    if (Seen()) return Verdict::Goes;
    return ageS >= kUnseenMostS ? Verdict::NeverSeen : Verdict::Stays;
}

bool RunFarDoubleSelftest() {
    int passed = 0, failed = 0;
    auto check = [&](bool ok, const char* what) {
        ok ? ++passed : ++failed;
        if (!ok) UE_LOGE("far_double selftest: FAIL -- %s", what);
    };
    using V = Watch::Verdict;
    // `s` seconds in steps of 0.05; the second of it at which the verdict was no longer Stays, -1 for none.
    auto run = [](Watch& w, float s, bool visible, float off, V& v) {
        for (float t = 0.05f; t <= s + 0.001f; t += 0.05f)
            if ((v = w.Step(0.05f, visible, off)) != V::Stays) return t;
        return -1.f;
    };
    V v = V::Stays;
    {
        Watch w;
        check(run(w, 60.f, false, 90.f, v) < 0.f, "one nobody saw waits");
        check(run(w, 2.f, true, 5.f, v) < 0.f, "it stays while it is looked at");
        const float t = run(w, 5.f, false, 90.f, v);
        check(v == V::Goes && t > 0.25f && t < 0.5f, "it goes when it is looked away from");
    }
    {
        Watch w;
        const float t = run(w, 60.f, true, 5.f, v);
        check(v == V::Goes && t > w.holdS - 0.2f && t < w.holdS + 0.2f, "a look held on it makes it go");
    }
    {
        Watch w;
        run(w, 2.f, true, 20.f, v);
        check(run(w, 0.2f, false, 90.f, v) < 0.f && run(w, 2.f, true, 20.f, v) < 0.f, "a blink of the check does not");
        const float t = run(w, 60.f, true, 20.f, v);
        check(v == V::Goes && t > 20.f, "in the picture but not looked at, it stays much longer");
    }
    {
        Watch w;
        run(w, 1.f, true, 55.f, v);
        check(run(w, 20.f, false, 90.f, v) < 0.f, "at the edge of the picture it was not seen");
        run(w, 200.f, false, 90.f, v);
        check(v == V::NeverSeen, "one nobody saw goes at last, unseen");
    }
    {
        coop::rare_roll::Clock c = NewClock();
        uint32_t rng = 20240517u;
        constexpr int kDays = 6000;
        int came = 0, last = 0, longest = 0;
        for (int64_t m = 0; m < static_cast<int64_t>(kDays) * 1440; ++m) {
            const int day = static_cast<int>(m / 1440), hour = static_cast<int>(m % 1440 / 60);
            if (!HourFits(hour, day) || !c.Due(m, rng)) continue;
            ++came;
            if (day - last > longest) longest = day - last;
            last = day;
        }
        const float every = static_cast<float>(kDays) / static_cast<float>(came ? came : 1);
        UE_LOGI("far_double selftest: over %d days it is chosen once in %.1f days, the longest wait %d days", kDays, every, longest);
        check(every > 3.f && every < 5.5f && longest <= 16, "it comes once in some days");
    }
    if (failed) UE_LOGE("far_double selftest: FAIL (%d/%d)", passed, passed + failed);
    else UE_LOGI("far_double selftest: ALL PASS (%d/%d)", passed, passed);
    return failed == 0;
}

}  // namespace coop::far_double
