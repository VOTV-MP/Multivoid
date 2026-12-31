// coop/moderation/feather_watch_selftest.cpp -- the un-gated selftest of feather_watch's count, run once per process. The times
// are pinned numbers, never a clock.

#include "coop/moderation/feather_watch.h"

#include "ue_wrap/core/log.h"

namespace coop::feather_watch {
namespace {

// How many times `nests` laid out `everyMs` apart are too many.
int Caught(Laid& laid, int nests, uint64_t everyMs, uint64_t from = 1) {
    int caught = 0;
    for (int i = 0; i < nests; ++i) caught += TooMany(laid, from + static_cast<uint64_t>(i) * everyMs);
    return caught;
}

int Caught(int nests, uint64_t everyMs) {
    Laid laid;
    return Caught(laid, nests, everyMs);
}

bool RunBody() {
    int pass = 0, total = 0;
    const auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) ++pass;
        else UE_LOGE("feather_watch selftest FAIL: %s", what);
    };
    check(Caught(5, 1000) == 0, "five nests in five seconds are nobody's business");
    check(Caught(6, 1000) == 1, "the sixth is one too many");
    check(Caught(6, kWindowMs / 5) == 0, "a sixth ten minutes after the first is not");
    check(Caught(6, kWindowMs / 5 - 1) == 1, "a sixth just inside the ten minutes is");
    check(Caught(200, 130'000) == 0, "a nest every two minutes and more is never the dupe");
    check(Caught(11, 1000) == 1 && Caught(12, 1000) == 2, "after the sixth the count is empty again");
    check(Caught(7, 11'000) == 1, "seven nests in a minute, as a journal of the dupe begins, are caught once");
    check(Caught(243, 5'700) == 40, "243 nests in 23 minutes, as it goes on, are caught at each sixth");
    Laid late;
    check(Caught(late, 5, 1000) == 0 && Caught(late, 5, 1000, kWindowMs + 10'000) == 0 && late.n == 5, "old nests leave the count");
    const bool ok = pass == total;
    if (ok) UE_LOGI("feather_watch selftest: ALL PASS (%d checks)", total);
    return ok;
}

}  // namespace

bool RunSelftest() {
    static const bool ok = RunBody();
    return ok;
}

}  // namespace coop::feather_watch
