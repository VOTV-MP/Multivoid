// coop/text/repertoire.cpp -- see coop/text/repertoire.h.

#include "coop/text/repertoire.h"

#include "ue_wrap/core/log.h"

namespace coop::text {
namespace {

// The tables are generated data: regenerate them, never hand-edit.
constexpr CodepointRange kRepertoire[] = {
#include "coop/text/repertoire_ranges.inc"
};
constexpr CodepointRange kIgnorable[] = {
#include "coop/text/ignorable_ranges.inc"
};
constexpr CodepointRange kMarks[] = {
#include "coop/text/mark_ranges.inc"
};

constexpr size_t kRepertoireCount = sizeof(kRepertoire) / sizeof(kRepertoire[0]);
constexpr size_t kIgnorableCount  = sizeof(kIgnorable) / sizeof(kIgnorable[0]);
constexpr size_t kMarkCount       = sizeof(kMarks) / sizeof(kMarks[0]);

bool Contains(const CodepointRange* t, size_t n, uint32_t cp) {
    size_t lo = 0, hi = n;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (cp < t[mid].begin)      hi = mid;
        else if (cp > t[mid].end)   lo = mid + 1;
        else                        return true;
    }
    return false;
}

}  // namespace

bool InRepertoire(uint32_t cp) { return Contains(kRepertoire, kRepertoireCount, cp); }

bool IsDefaultIgnorable(uint32_t cp) { return Contains(kIgnorable, kIgnorableCount, cp); }

bool IsCombiningMark(uint32_t cp) { return Contains(kMarks, kMarkCount, cp); }

bool AnyRepertoireCodepoint(bool (*pred)(uint32_t)) {
    for (size_t i = 0; i < kRepertoireCount; ++i)
        for (uint32_t c = kRepertoire[i].begin; c <= kRepertoire[i].end; ++c)
            if (pred(c)) return true;
    return false;
}

bool RunRepertoireSelftest() {
    int pass = 0, total = 0;
    auto ok = [&](bool cond, const char* what) {
        ++total;
        if (cond) ++pass;
        else UE_LOGE("repertoire selftest: FAIL -- %s", what);
    };

    // The binary search is only correct on a sorted, disjoint table, and the
    // table is generated -- so assert the shape here rather than trusting the
    // generator. A regenerated table that overlaps would make membership depend
    // on which half the search happened to land in.
    auto wellFormed = [&](const CodepointRange* t, size_t n, const char* what) {
        bool good = n > 0;
        for (size_t i = 0; i < n && good; ++i) {
            if (t[i].begin > t[i].end) good = false;
            if (i && t[i].begin <= t[i - 1].end) good = false;
        }
        ok(good, what);
    };
    wellFormed(kRepertoire, kRepertoireCount, "repertoire table is sorted and disjoint");
    wellFormed(kIgnorable, kIgnorableCount, "ignorable table is sorted and disjoint");

    // The membership facts the novelty ledger and the name filter rest on. Two IN (Latin and Cyrillic,
    // and an emoji), two OUT (a script outside the table, and an invisible character).
    ok(InRepertoire(U'A') && InRepertoire(0x043F), "Latin and Cyrillic are in");
    // U+0141 L-stroke, U+015E S-cedilla, U+0393 capital gamma -- Michal, Gunes and Giorgos spelled properly.
    ok(InRepertoire(0x0141) && InRepertoire(0x015E) && InRepertoire(0x0393),
       "Latin Extended-A/B and Greek are in");
    // U+03A2 sits inside the Greek block and is permanently unassigned in Unicode.
    ok(!InRepertoire(0x03A2),
       "an unassigned Greek codepoint stays OUT (the block has holes)");
    ok(InRepertoire(0x1F600), "an astral emoji is in");
    ok(!InRepertoire(0x4E2D) && !InRepertoire(0x4E00), "hanzi is OUT");
    ok(InRepertoire(0xFFFD), "U+FFFD, the replacement character, is in");
    ok(!InRepertoire(0xFE0F) && !InRepertoire(0xE007F), "ignorables are OUT (they draw nothing)");
    // A private-use codepoint means whatever one font says it means, so it can never be a shared,
    // uniqueness-bearing character in somebody's name.
    ok(!InRepertoire(0xE50A) && !InRepertoire(0xF8FF),
       "private-use is OUT (a vendor logo is not a character)");
    ok(InRepertoire(0x2014) && InRepertoire(0x2019) && InRepertoire(0x201C) &&
       InRepertoire(0x2026) && InRepertoire(0x20BD),
       "em dash, curly quotes, ellipsis and the ruble sign are in");
    ok(InRepertoire(0x05D0) && InRepertoire(0x0E01) && InRepertoire(0x0627),
       "Hebrew, Thai and Arabic are in");
    // Combining marks are in: Thaana, Tamil, Thai, Arabic and Hebrew are written with them.
    ok(InRepertoire(0x0301), "a combining mark is in");
    ok(InRepertoire(0x07A6) && InRepertoire(0x0BBE) && InRepertoire(0x0E48) &&
       InRepertoire(0x064B) && InRepertoire(0x05B7),
       "the Thaana, Tamil, Thai, Arabic and Hebrew marks are in");
    ok(!InRepertoire(0x034F), "U+034F stays OUT: it is a mark, but it is Default_Ignorable and draws nothing");
    ok(IsCombiningMark(0x0301) && IsCombiningMark(0x07A6) && !IsCombiningMark(0x034F),
       "the generated mark table lists the DRAWABLE marks and omits U+034F");
    ok(!IsCombiningMark(U'A') && !IsCombiningMark(0x05D0),
       "a base letter is not a mark (the leading-mark rule must not eat real text)");
    ok(InRepertoire(U' '), "the space is in");
    ok(InRepertoire(0x055B), "the adjudicated zero-advance residue (Armenian punctuation) is in");

    // The denylist row. U+034F is the measured hole: advance 0 in Fixedsys AND
    // Roboto, accepted mid-name, distinct fold key, zero pixels.
    ok(IsDefaultIgnorable(0x034F) && IsDefaultIgnorable(0x200B) &&
       IsDefaultIgnorable(0xFEFF) && IsDefaultIgnorable(0x3164),
       "the ignorable set covers CGJ, ZWSP, BOM and HANGUL FILLER");
    ok(!IsDefaultIgnorable(U' ') && !IsDefaultIgnorable(0x00A0),
       "a space is not ignorable, and neither is NBSP (it carries real advance)");

    UE_LOGI("repertoire selftest: %s (%d/%d) -- %zu repertoire ranges",
            pass == total ? "PASS" : "FAIL", pass, total, kRepertoireCount);
    return pass == total;
}

}  // namespace coop::text
