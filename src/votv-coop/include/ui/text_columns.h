// ui/text_columns.h -- how wide a line is drawn, in columns, for a screen that lays a text out without measuring it.

#pragma once

#include <cstddef>
#include <string>

namespace ui {

// A character of the East Asian scripts is two columns, any other one.
inline size_t TextColumns(const std::wstring& s) {
    size_t n = 0;
    for (const wchar_t c : s) n += c >= 0x2E80 ? 2 : 1;
    return n;
}

// `s` in at most `columns` columns (3 or more): a longer one is cut and ends in three dots. No pair of surrogates is
// parted.
inline std::wstring CutColumns(const std::wstring& s, size_t columns) {
    if (TextColumns(s) <= columns) return s;
    size_t n = 0, width = 3;
    while (n < s.size()) {
        width += s[n] >= 0x2E80 ? 2 : 1;
        if (width > columns) break;
        ++n;
    }
    if (n > 0 && s[n - 1] >= 0xD800 && s[n - 1] <= 0xDBFF) --n;
    return s.substr(0, n) + L"...";
}

}  // namespace ui
