// ue_wrap/cooked/package_bytes.cpp -- see package_bytes.h.

#include "package_bytes.h"

#include "miniz.h"

#include <algorithm>
#include <array>

namespace ue_wrap::cooked {

namespace {

char Lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
char Upper(char c) { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }

const std::array<uint32_t, 256>& OldCrcTable() {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i << 24;
            for (int k = 0; k < 8; ++k) c = (c & 0x80000000u) ? (c << 1) ^ 0x04C11DB7u : c << 1;
            t[i] = c;
        }
        return t;
    }();
    return table;
}

}  // namespace

uint32_t NameHash(std::string_view text) {
    const auto& table = OldCrcTable();
    uint32_t old = 0;
    for (const char c : text) old = (old >> 8) ^ table[(old ^ static_cast<uint8_t>(Upper(c))) & 0xFF];
    std::vector<uint8_t> wide(text.size() * 4, 0);
    for (size_t i = 0; i < text.size(); ++i) wide[i * 4] = static_cast<uint8_t>(text[i]);
    const uint32_t preserving = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, wide.data(), wide.size()));
    return (old & 0xFFFF) | ((preserving & 0xFFFF) << 16);
}

void NameTable::Pack(std::string_view text, int32_t* index, int32_t* number) {
    std::string_view base = text;
    int32_t n = 0;
    const size_t at = text.rfind('_');
    if (at != std::string_view::npos && at > 0 && at + 1 < text.size()) {
        const std::string_view digits = text.substr(at + 1);
        uint64_t value = 0;
        bool numeric = digits == "0" || digits[0] != '0';
        for (const char c : digits) {
            if (c < '0' || c > '9' || value > 0x7FFFFFFF) {
                numeric = false;
                break;
            }
            value = value * 10 + static_cast<uint64_t>(c - '0');
        }
        if (numeric && value < 0x7FFFFFFF) {
            base = text.substr(0, at);
            n = static_cast<int32_t>(value) + 1;
        }
    }
    *number = n;
    if (!frozen_) {
        seen_.emplace(base);
        *index = 0;
        return;
    }
    const auto found = index_.find(base);
    *index = found != index_.end() ? found->second : 0;
}

void NameTable::Freeze() {
    ordered_.assign(seen_.begin(), seen_.end());
    std::sort(ordered_.begin(), ordered_.end(), [](const std::string& a, const std::string& b) {
        const bool less = std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                                       [](char x, char y) { return Lower(x) < Lower(y); });
        if (less) return true;
        const bool more = std::lexicographical_compare(b.begin(), b.end(), a.begin(), a.end(),
                                                       [](char x, char y) { return Lower(x) < Lower(y); });
        return !more && a < b;
    });
    for (size_t i = 0; i < ordered_.size(); ++i) index_[ordered_[i]] = static_cast<int32_t>(i);
    frozen_ = true;
}

uint16_t HalfOf(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, 4);
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const int exponent = static_cast<int>((bits >> 23) & 0xFF) - 127 + 15;
    uint32_t mantissa = bits & 0x7FFFFFu;
    if (exponent >= 31) return static_cast<uint16_t>(sign | 0x7C00u);
    uint32_t half = 0, rest = 0, middle = 0;
    if (exponent <= 0) {
        const int shift = 14 - exponent;
        if (shift > 24) return static_cast<uint16_t>(sign);
        mantissa |= 0x800000u;
        half = mantissa >> shift;
        rest = mantissa & ((1u << shift) - 1u);
        middle = 1u << (shift - 1);
    } else {
        half = (static_cast<uint32_t>(exponent) << 10) | (mantissa >> 13);
        rest = mantissa & 0x1FFFu;
        middle = 0x1000u;
    }
    if (rest > middle || (rest == middle && (half & 1u))) ++half;
    return static_cast<uint16_t>(sign | half);
}

}  // namespace ue_wrap::cooked
