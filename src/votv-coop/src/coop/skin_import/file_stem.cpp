// coop/skin_import/file_stem.cpp -- see file_stem.h.

#include "file_stem.h"

#include "coop/text/utf8_codec.h"

#include <windows.h>  // GetStringTypeW

#include <vector>

namespace coop::skin_import {
namespace {

constexpr size_t kStemMax = 60;

// Whether Windows takes the name for a device whatever its extension. A port's number may be a superscript digit.
// CONIN$ and CONOUT$ cannot be spelled by a stem: `$` never passes.
bool IsDevice(const std::wstring& stem) {
    if (stem.size() == 3) {
        for (const wchar_t* const device : {L"CON", L"PRN", L"AUX", L"NUL"})
            if (::_wcsicmp(stem.c_str(), device) == 0) return true;
    }
    if (stem.size() != 4 || (::_wcsnicmp(stem.c_str(), L"COM", 3) != 0 && ::_wcsnicmp(stem.c_str(), L"LPT", 3) != 0))
        return false;
    const wchar_t d = stem[3];
    return (d >= L'0' && d <= L'9') || d == 0x00B9 || d == 0x00B2 || d == 0x00B3;
}

}  // namespace

std::wstring FileStem(const std::string& title) {
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(title.data(), title.size(), &wide)) wide.clear();
    std::vector<WORD> kinds(wide.size());
    if (!wide.empty() && !::GetStringTypeW(CT_CTYPE1, wide.data(), static_cast<int>(wide.size()), kinds.data()))
        wide.clear();
    std::wstring out;
    for (size_t i = 0; i < wide.size(); ++i) {
        const wchar_t c = wide[i];
        if (c >= 0xD800 && c <= 0xDFFF) continue;
        if (!(kinds[i] & (C1_ALPHA | C1_DIGIT)) && c != L' ' && c != L'-' && c != L'_') continue;
        if (c == L' ' && (out.empty() || out.back() == L' ')) continue;
        out.push_back(c);
    }
    if (out.size() > kStemMax) out.resize(kStemMax);
    while (!out.empty() && out.back() == L' ') out.pop_back();
    if (IsDevice(out)) out.insert(out.begin(), L'_');
    return out.empty() ? std::wstring(L"skin") : out;
}

}  // namespace coop::skin_import
