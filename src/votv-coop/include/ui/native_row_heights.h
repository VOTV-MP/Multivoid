// ui/native_row_heights.h -- where the rows of a windowed list (ui/native_row_list) stand: every row is `rowH` high, and a
// row with a head is `headH` higher, the head lying at its top. Pure arithmetic, no engine call.

#pragma once

#include <vector>

namespace ui::native_row_heights {

struct Heights {
    float rowH = 0.f;
    float headH = 0.f;
    std::vector<int> heads;   // the ranks of the rows with a head, rising

    // Where row `rank` starts; the count of rows gives where the last one ends.
    float Top(int rank) const;
    float HeightOf(int rank) const;
    float Whole(int count) const { return Top(count); }
    // How far a list `listH` high scrolls over `count` rows.
    float MaxOffset(int count, float listH) const;
    // The row that lies at `offset`; an offset past the last one (an overscroll) is the end, one before the start row 0.
    int FirstAt(float offset, int count, float listH) const;
};

// The boot selftest (once per process): rows with no head against plain multiplication, and offsets around heads. Logs
// `native_row_heights selftest: N/N PASS` or the first failing case.
bool RunSelftest();

}  // namespace ui::native_row_heights
