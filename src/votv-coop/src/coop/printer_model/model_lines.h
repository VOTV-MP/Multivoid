// coop/printer_model/model_lines.h (the src tree, private) -- what the text readers of a printer model share: lines,
// words and numbers. Numbers are read and printed by from_chars and to_chars, so no locale reaches them; a printed float
// is the shortest fixed form that reads back as the same float.

#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::printer_model::lines {

inline void SkipBom(std::string_view& text) {
    if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.remove_prefix(3);
}

// The next line of `rest` without its '\n' and one '\r' before it. False when nothing is left.
inline bool NextLine(std::string_view& rest, std::string_view& line) {
    if (rest.empty()) return false;
    const size_t end = rest.find('\n');
    line = rest.substr(0, end);
    rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    return true;
}

inline bool IsBlank(char c) { return c == ' ' || c == '\t'; }

inline std::string_view Trim(std::string_view s) {
    while (!s.empty() && IsBlank(s.front())) s.remove_prefix(1);
    while (!s.empty() && IsBlank(s.back())) s.remove_suffix(1);
    return s;
}

// The next word of `rest`, which keeps what follows it. Empty when there is none.
inline std::string_view NextWord(std::string_view& rest) {
    size_t at = 0;
    while (at < rest.size() && IsBlank(rest[at])) ++at;
    size_t end = at;
    while (end < rest.size() && !IsBlank(rest[end])) ++end;
    const std::string_view word = rest.substr(at, end - at);
    rest.remove_prefix(end);
    return word;
}

// The whole of `word` as a finite float. A magnitude below the smallest float is 0; one above the largest is refused.
inline bool ParseFloat(std::string_view word, float& out) {
    if (word.size() > 1 && word[0] == '+' && word[1] != '-') word.remove_prefix(1);
    const char* const end = word.data() + word.size();
    float value = 0.f;
    const std::from_chars_result r = std::from_chars(word.data(), end, value);
    if (r.ptr != end || word.empty()) return false;
    if (r.ec == std::errc::result_out_of_range) {
        double wide = 0.0;
        const std::from_chars_result again = std::from_chars(word.data(), end, wide);
        if (again.ec != std::errc() || !(std::fabs(wide) < 1.0)) return false;
        value = static_cast<float>(wide);
    } else if (r.ec != std::errc()) {
        return false;
    }
    if (!std::isfinite(value)) return false;
    out = value;
    return true;
}

inline void AppendFloat(std::string& out, float value) {
    char buf[64];
    const std::to_chars_result r = std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::fixed);
    out.append(buf, r.ptr);
}

inline void AppendUint(std::string& out, uint32_t value) {
    char buf[16];
    const std::to_chars_result r = std::to_chars(buf, buf + sizeof(buf), value);
    out.append(buf, r.ptr);
}

}  // namespace coop::printer_model::lines
