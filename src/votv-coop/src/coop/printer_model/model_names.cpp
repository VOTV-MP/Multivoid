// coop/printer_model/model_names.cpp -- see coop/printer_model/model_names.h.

#include "coop/printer_model/model_names.h"

#include "coop/text/case_fold.h"
#include "coop/text/utf8_codec.h"

namespace coop::printer_model {
namespace {

bool IsControl(uint32_t c) {
    // The C0 and C1 controls, DEL, and the two line separators.
    return c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0x2028 || c == 0x2029;
}

bool IsBidiControl(uint32_t c) {
    return c == 0x061C || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069);
}

bool IsFullwidthBlock(uint32_t c) { return c >= 0xFF00 && c <= 0xFFEF; }

// Every code point of `utf8` passes `refused`; false for ill-formed UTF-8.
template <typename Refused>
bool EveryCharPasses(std::string_view utf8, Refused refused) {
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(utf8.data(), utf8.size(), &wide)) return false;
    for (size_t i = 0; i < wide.size();) {
        uint32_t c = 0;
        const size_t units = coop::text::DecodeCodepoint(wide, i, &c);
        if (refused(c)) return false;
        i += units ? units : 1;
    }
    return true;
}

bool NameCharsPass(std::string_view utf8) {
    if (utf8.find("..") != std::string_view::npos) return false;
    return EveryCharPasses(utf8, [](uint32_t c) {
        return IsRefusedPathChar(c) || IsControl(c) || IsBidiControl(c) || IsFullwidthBlock(c);
    });
}

char Upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

// CON PRN AUX NUL CONIN$ CONOUT$, and COM and LPT followed by one digit, superscript one to three included.
bool IsDeviceName(std::string_view stem) {
    char up[8] = {};
    if (stem.size() >= sizeof(up)) return false;
    for (size_t i = 0; i < stem.size(); ++i) up[i] = Upper(stem[i]);
    const std::string_view s(up, stem.size());
    for (const std::string_view fixed : {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"})
        if (s == fixed) return true;
    if (s.size() < 4 || (s.substr(0, 3) != "COM" && s.substr(0, 3) != "LPT")) return false;
    const std::string_view digit = s.substr(3);
    if (digit.size() == 1) return digit[0] >= '0' && digit[0] <= '9';
    return digit == "\xC2\xB9" || digit == "\xC2\xB2" || digit == "\xC2\xB3";
}

}  // namespace

bool IsRefusedPathChar(uint32_t c) {
    return c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
           c == '|';
}

Refusal CheckName(std::string_view utf8) {
    if (utf8.empty() || utf8.size() > kNameMaxBytes) return Refusal::BadName;
    return NameCharsPass(utf8) ? Refusal::None : Refusal::BadName;
}

Refusal CheckTextureName(std::string_view utf8) {
    if (utf8.size() > kTextureNameMaxBytes) return Refusal::BadName;
    return utf8.empty() || NameCharsPass(utf8) ? Refusal::None : Refusal::BadName;
}

Refusal CheckModelName(std::string_view utf8) {
    if (utf8.empty() || utf8.size() > kModelNameMaxBytes || utf8 == ".") return Refusal::BadName;
    if (utf8.find("..") != std::string_view::npos || utf8.back() == '.' || utf8.back() == ' ') return Refusal::BadName;
    if (!EveryCharPasses(utf8, [](uint32_t c) {
            return IsRefusedPathChar(c) || IsBidiControl(c) || IsFullwidthBlock(c);
        }))
        return Refusal::BadName;
    std::string_view stem = utf8.substr(0, utf8.find('.'));
    while (!stem.empty() && stem.back() == ' ') stem.remove_suffix(1);
    return IsDeviceName(stem) ? Refusal::BadName : Refusal::None;
}

std::u32string FoldName(std::string_view utf8) {
    std::u32string out;
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(utf8.data(), utf8.size(), &wide)) return out;
    out.reserve(wide.size());
    for (size_t i = 0; i < wide.size();) {
        uint32_t c = 0;
        const size_t units = coop::text::DecodeCodepoint(wide, i, &c);
        out.push_back(static_cast<char32_t>(coop::text::CaseFold(c)));
        i += units ? units : 1;
    }
    return out;
}

}  // namespace coop::printer_model
