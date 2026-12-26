// ue_wrap/cooked/package_bytes.h -- what both halves of a cooked package are written with: a little-endian byte sink,
// the package's name table with its hashes, and the half float. Private to ue_wrap/cooked.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace ue_wrap::cooked {

// The 4 bytes after a name-table string: low half a case-insensitive CRC in the engine's old table form, high half a
// case-preserving CRC-32 over 4 bytes a character. ASCII text.
uint32_t NameHash(std::string_view text);

// Two passes over the same writer: the first collects the names it packs, Freeze orders them, the second writes indices.
class NameTable {
public:
    void Add(std::string_view text) { seen_.emplace(text); }   // as it is, with no number split off
    // An FName's two numbers for `text`: a trailing _<n> with no leading zero is the number n+1.
    void Pack(std::string_view text, int32_t* index, int32_t* number);
    void Freeze();
    const std::vector<std::string>& Ordered() const { return ordered_; }

private:
    std::set<std::string, std::less<>> seen_;
    std::map<std::string, int32_t, std::less<>> index_;
    std::vector<std::string> ordered_;
    bool frozen_ = false;
};

class Bytes {
public:
    explicit Bytes(NameTable& names) : names_(names) {}

    std::vector<uint8_t> b;

    size_t Size() const { return b.size(); }
    NameTable& Names() { return names_; }   // for a part written on its own and appended
    void Raw(const void* data, size_t len) {
        const auto* p = static_cast<const uint8_t*>(data);
        b.insert(b.end(), p, p + len);
    }
    void Zeros(size_t len) { b.insert(b.end(), len, uint8_t{0}); }

    template <class T>
    void Put(T value) {
        static_assert(std::is_arithmetic_v<T>);
        uint8_t raw[sizeof(T)];
        std::memcpy(raw, &value, sizeof(T));
        Raw(raw, sizeof(T));
    }
    void U8(uint8_t v) { Put(v); }
    void U16(uint16_t v) { Put(v); }
    void I16(int16_t v) { Put(v); }
    void I32(int32_t v) { Put(v); }
    void U32(uint32_t v) { Put(v); }
    void I64(int64_t v) { Put(v); }
    void F32(float v) { Put(v); }
    void Flag(bool v) { I32(v ? 1 : 0); }

    // Writes `value` over 4 bytes already written at `at`.
    void Patch32(size_t at, int32_t value) { std::memcpy(b.data() + at, &value, 4); }
    void Patch64(size_t at, int64_t value) { std::memcpy(b.data() + at, &value, 8); }

    void Name(std::string_view text) {
        int32_t index = 0, number = 0;
        names_.Pack(text, &index, &number);
        I32(index);
        I32(number);
    }
    // A counted, NUL-terminated ASCII string; an empty one is the count 0 alone.
    void String(std::string_view text) {
        if (text.empty()) {
            I32(0);
            return;
        }
        I32(static_cast<int32_t>(text.size() + 1));
        Raw(text.data(), text.size());
        U8(0);
    }

private:
    NameTable& names_;
};

// An IEEE half from a float, rounded to nearest, ties to even.
uint16_t HalfOf(float value);

}  // namespace ue_wrap::cooked
