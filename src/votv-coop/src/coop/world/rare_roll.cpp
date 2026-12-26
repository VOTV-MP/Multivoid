// coop/world/rare_roll.cpp -- see coop/world/rare_roll.h.

#include "coop/world/rare_roll.h"

#include "ue_wrap/core/log.h"

namespace coop::rare_roll {

bool RunRareRollSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) ++pass;
        else UE_LOGE("rare_roll selftest FAIL: %s", what);
    };
    // 4000 days whose nights, 22:00 to 6:00, are slept through: how many come up, and the longest wait.
    auto days = [](Clock c, int& longest) {
        uint32_t rng = 0x2545F491u;
        int n = 0;
        int64_t last = 0;
        longest = 0;
        for (int64_t m = 0; m < 4000ll * 1440; ++m) {
            const int64_t t = m % 1440;
            if (t < 360 || t >= 1320) continue;
            if (!c.Due(m, rng)) continue;
            ++n;
            if (m - last > longest) longest = static_cast<int>(m - last);
            last = m;
        }
        return n;
    };
    int longest = 0;
    Clock c;
    c.chance = 0.05f;
    const int n = days(c, longest);
    UE_LOGI("rare_roll selftest: at 5 in 100 it comes up once in %.1f days, the longest wait %.1f days", 4000.0 / n, longest / 1440.0);
    check(n > 1000 && n < 1800, "five in a hundred comes up about every third day");
    c.chance = 0.f;
    c.rise = 0.004f;
    const int r = days(c, longest);
    UE_LOGI("rare_roll selftest: at 0 and 4 in 1000 more each time, once in %.1f days, the longest wait %.1f days", 4000.0 / r, longest / 1440.0);
    check(r > 900 && r < 2000 && longest < 14 * 1440, "a rising chance keeps the longest wait short");
    c.rise = 0.f;
    check(days(c, longest) == 0, "none in a hundred never does");
    Clock j;
    j.chance = 1.f;
    uint32_t rng = 7u;
    check(!j.Due(1000, rng), "the first look only sets the clock");
    check(!j.Due(1000 + 500, rng), "a roll slept through is lost");
    check(!j.Due(100, rng) && j.next <= 300, "a time gone back starts anew");
    check(j.Due(j.next, rng), "the next one is not");
    UE_LOGI("rare_roll selftest: %s (%d/%d)", pass == total ? "ALL PASS" : "FAIL", pass, total);
    return pass == total;
}

}  // namespace coop::rare_roll
