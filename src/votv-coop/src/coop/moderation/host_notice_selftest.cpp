// coop/moderation/host_notice_selftest.cpp -- the un-gated selftest of host_notice_core's count, run once a process.
// Every case runs on a Counter of its own; the times are pinned numbers, never a clock.

#include "coop/moderation/host_notice_core.h"

#include "ue_wrap/core/log.h"

#include <cstdint>
#include <mutex>

namespace coop::moderation::host_notice {
namespace {

bool RunBody() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("host_notice selftest FAIL: %s", what);
    };

    const Row& row = RowOf(Kind::Nests);
    const int limit = row.limit;
    const uint64_t window = row.windowMs;
    constexpr uint64_t kStartMs = 1000;
    // `times` counts by `slot`, a second apart from `fromMs`; how many of them told.
    const auto feed = [](Counter& c, int slot, int times, uint64_t fromMs, int& n) {
        int told = 0;
        for (int i = 0; i < times; ++i)
            if (c.Count(slot, Kind::Nests, fromMs + static_cast<uint64_t>(i) * 1000, n)) ++told;
        return told;
    };
    int n = 0;

    // 1. Below the limit, at it, and the next one after it.
    {
        Counter c;
        check(feed(c, 1, limit - 1, kStartMs, n) == 0 && n == limit - 1, "below the limit nothing is told");
        const uint64_t at = kStartMs + static_cast<uint64_t>(limit - 1) * 1000;
        check(c.Count(1, Kind::Nests, at, n) && n == limit, "the count that reaches the limit tells");
        check(!c.Count(1, Kind::Nests, at + 1000, n), "the count after a telling tells nothing");
    }
    // 2. Past the window the old ones no longer count.
    {
        Counter c;
        feed(c, 1, limit - 1, kStartMs, n);
        check(!c.Count(1, Kind::Nests, kStartMs + window + 60000, n) && n == 1,
              "counts older than the window are not counted");
    }
    // 3. A second telling is held back for a whole window from the first, then told again.
    {
        Counter c;
        const uint64_t toldAt = kStartMs + static_cast<uint64_t>(limit - 1) * 1000;
        check(feed(c, 1, limit, kStartMs, n) == 1, "a row of the limit tells once");
        check(feed(c, 1, limit, kStartMs + 100000, n) == 0, "a second row inside the window is held back");
        check(!c.Count(1, Kind::Nests, toldAt + window - 1, n), "a moment short of the window it is still held back");
        check(c.Count(1, Kind::Nests, toldAt + window, n) && n == limit, "a whole window after the telling it is told again");
    }
    // 4. Two slots are counted apart.
    {
        Counter c;
        feed(c, 1, limit - 1, kStartMs, n);
        check(feed(c, 2, limit - 1, kStartMs, n) == 0, "one slot's counts are not another's");
        check(c.Count(1, Kind::Nests, kStartMs + 60000, n), "the first slot reaches its limit");
        check(c.Count(2, Kind::Nests, kStartMs + 61000, n), "and the second slot its own");
    }
    // 5. A slot that changes hands starts empty: neither its counts nor a telling stay.
    {
        Counter c;
        feed(c, 1, limit - 1, kStartMs, n);
        c.Clear(1);
        check(!c.Count(1, Kind::Nests, kStartMs + 60000, n) && n == 1, "a cleared slot has no counts");
        feed(c, 1, limit, kStartMs + 70000, n);
        c.Clear(1);
        check(feed(c, 1, limit, kStartMs + 100000, n) == 1, "and is held back by no earlier telling");
    }

    if (pass == total) {
        UE_LOGI("host_notice selftest: ALL PASS (%d checks)", total);
        return true;
    }
    return false;
}

}  // namespace

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunBody(); });
    return verdict;
}

}  // namespace coop::moderation::host_notice
