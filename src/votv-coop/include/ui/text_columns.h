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

}  // namespace ui
