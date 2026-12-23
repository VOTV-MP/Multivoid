// coop/text/drawn_set.cpp -- see coop/text/drawn_set.h.

#include "coop/text/drawn_set.h"

#include "coop/text/repertoire.h"  // CodepointRange
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstddef>

namespace coop::text {
namespace {

constexpr CodepointRange kDrawn[] = {
#include "coop/text/drawn_ranges.inc"
};

constexpr size_t kDrawnCount = sizeof(kDrawn) / sizeof(kDrawn[0]);

}  // namespace

bool DrawnInAName(uint32_t cp) {
    const CodepointRange* end = kDrawn + kDrawnCount;
    const CodepointRange* it = std::upper_bound(
        kDrawn, end, cp, [](uint32_t k, const CodepointRange& r) { return k < r.begin; });
    return it != kDrawn && cp <= (it - 1)->end;
}

bool RunDrawnSetSelftest() {
    int pass = 0, total = 0;
    auto ok = [&](bool cond, const char* what) {
        ++total;
        if (cond) ++pass;
        else UE_LOGE("drawn-set selftest: FAIL -- %s", what);
    };

    // The binary search is only correct on a sorted, disjoint table.
    bool wellFormed = true;
    for (size_t i = 0; i < kDrawnCount && wellFormed; ++i) {
        if (kDrawn[i].begin > kDrawn[i].end) wellFormed = false;
        if (i && kDrawn[i].begin <= kDrawn[i - 1].end) wellFormed = false;
    }
    ok(wellFormed, "the drawn table is sorted and disjoint");

    ok(DrawnInAName(U'A') && DrawnInAName(0x043F) && DrawnInAName(0x0141) && DrawnInAName(0x0393),
       "Latin, Cyrillic, Latin Extended and Greek are drawn");
    ok(DrawnInAName(0x4E2D) && DrawnInAName(0xD55C) && DrawnInAName(0x30D7),
       "hanzi, a Hangul syllable and katakana are drawn");
    ok(DrawnInAName(0x05D0) && DrawnInAName(0x0E01) && DrawnInAName(0x0627),
       "Hebrew, Thai and Arabic are drawn");
    ok(DrawnInAName(0x1F600), "an astral emoji is drawn");
    ok(!DrawnInAName(0x03A2), "an unassigned codepoint is not");
    ok(!DrawnInAName(0xFE0F) && !DrawnInAName(0x200B), "ignorables are not");
    ok(!DrawnInAName(0xE50A) && !DrawnInAName(0xF8FF), "private use is not");
    ok(!DrawnInAName(0x1200), "Ethiopic is not: the fonts of a name have no face for it");

    UE_LOGI("drawn-set selftest: %s (%d/%d) -- %zu ranges",
            pass == total ? "PASS" : "FAIL", pass, total, kDrawnCount);
    return pass == total;
}

}  // namespace coop::text
