// ui/native_row_heights.cpp -- see ui/native_row_heights.h.

#include "ui/native_row_heights.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>

namespace ui::native_row_heights {

float Heights::Top(int rank) const {
    const auto before = std::lower_bound(heads.begin(), heads.end(), rank) - heads.begin();
    return rank * rowH + static_cast<float>(before) * headH;
}

float Heights::HeightOf(int rank) const {
    return std::binary_search(heads.begin(), heads.end(), rank) ? rowH + headH : rowH;
}

float Heights::MaxOffset(int count, float listH) const { return std::max(0.f, Whole(count) - listH); }

int Heights::FirstAt(float offset, int count, float listH) const {
    const float at = std::min(offset, MaxOffset(count, listH));
    int passed = 0;   // the rows with a head that lie wholly above `at`
    for (const int head : heads) {
        const float top = head * rowH + passed * headH;
        if (at < top) break;
        if (at < top + rowH + headH) return head;
        ++passed;
    }
    return std::max(0, static_cast<int>(std::floor((at - passed * headH) / rowH)));
}

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        int total = 0, pass = 0;
        std::string firstFail;
        const auto expect = [&](bool ok, const char* what) {
            ++total;
            if (ok) ++pass;
            else if (firstFail.empty()) firstFail = what;
        };

        const Heights plain{30.f, 20.f, {}};
        bool tops = true, firsts = true;
        for (int rank = 0; rank < 1000; ++rank) {
            tops = tops && plain.Top(rank) == rank * 30.f && plain.HeightOf(rank) == 30.f;
            firsts = firsts && plain.FirstAt(rank * 30.f, 2000, 300.f) == rank &&
                     plain.FirstAt(rank * 30.f + 29.5f, 2000, 300.f) == rank;
        }
        expect(tops, "with no head a row starts at rank x rowH");
        expect(firsts, "with no head an offset reads its row");
        expect(plain.Whole(40) == 1200.f && plain.MaxOffset(40, 300.f) == 900.f && plain.MaxOffset(5, 300.f) == 0.f,
               "with no head the whole height and the last offset");
        expect(plain.FirstAt(5000.f, 40, 300.f) == 30 && plain.FirstAt(-12.f, 40, 300.f) == 0,
               "with no head an offset past an end is that end");

        // Heads on rows 0 and 3: row 0 is 0..50, rows 1 and 2 30 each, row 3 is 110..160, row 4 starts at 160.
        const Heights two{30.f, 20.f, {0, 3}};
        expect(two.Top(0) == 0.f && two.Top(1) == 50.f && two.Top(3) == 110.f && two.Top(4) == 160.f,
               "where rows start around heads");
        expect(two.HeightOf(0) == 50.f && two.HeightOf(1) == 30.f && two.HeightOf(3) == 50.f, "the height of a row");
        expect(two.Whole(10) == 340.f && two.MaxOffset(10, 100.f) == 240.f && two.Whole(3) == 110.f,
               "the whole height counts the heads of the rows it has");
        expect(two.FirstAt(10.f, 10, 100.f) == 0 && two.FirstAt(125.f, 10, 100.f) == 3, "an offset inside a head");
        expect(two.FirstAt(50.f, 10, 100.f) == 1 && two.FirstAt(110.f, 10, 100.f) == 3 &&
                   two.FirstAt(160.f, 10, 100.f) == 4 && two.FirstAt(159.f, 10, 100.f) == 3 &&
                   two.FirstAt(49.f, 10, 100.f) == 0,
               "an offset at a row's top and just above it");
        expect(two.FirstAt(9999.f, 10, 100.f) == two.FirstAt(240.f, 10, 100.f) && two.FirstAt(240.f, 10, 100.f) == 6,
               "an offset past the end");
        const Heights middle{30.f, 20.f, {2}};
        expect(middle.Top(2) == 60.f && middle.Top(3) == 110.f && middle.FirstAt(59.f, 8, 60.f) == 1 &&
                   middle.FirstAt(60.f, 8, 60.f) == 2 && middle.FirstAt(109.f, 8, 60.f) == 2 &&
                   middle.FirstAt(110.f, 8, 60.f) == 3,
               "a head in the middle");
        expect(two.Whole(0) == 0.f && two.MaxOffset(0, 100.f) == 0.f && two.FirstAt(75.f, 0, 100.f) == 0 &&
                   plain.FirstAt(75.f, 0, 100.f) == 0,
               "no rows");

        verdict = firstFail.empty();
        if (verdict) UE_LOGI("native_row_heights selftest: %d/%d PASS", pass, total);
        else UE_LOGE("native_row_heights selftest FAIL: %s (%d of %d passed)", firstFail.c_str(), pass, total);
    });
    return verdict;
}

}  // namespace ui::native_row_heights
