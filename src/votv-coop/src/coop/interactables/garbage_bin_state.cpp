// coop/interactables/garbage_bin_state.cpp -- see coop/interactables/garbage_bin_state.h.

#include "coop/interactables/garbage_bin_state.h"

#include <unordered_set>
#include <utility>

namespace coop::garbage_bin_state {
namespace {

constexpr size_t kHeadBytes = 2;   // version, key length

// A key, length-prefixed, ASCII, 1..31 chars; false on a length the body cannot hold.
bool ReadKey(const std::vector<uint8_t>& b, size_t& o, std::wstring& out) {
    if (o >= b.size()) return false;
    const size_t n = b[o++];
    if (n == 0 || n > kMaxKeyChars || o + n > b.size()) return false;
    out.clear();
    for (size_t i = 0; i < n; ++i) {
        if (b[o + i] == 0 || b[o + i] > 0x7F) return false;
        out.push_back(static_cast<wchar_t>(b[o + i]));
    }
    o += n;
    return true;
}

}  // namespace

// Empty when the state cannot be said: a key past what a body carries, or a count past a u16.
std::vector<uint8_t> Pack(const std::wstring& binKey, const State& st) {
    if (binKey.empty() || binKey.size() > kMaxKeyChars || st.keys.size() > 0xFFFF) return {};
    std::vector<uint8_t> out;
    out.reserve(kHeadBytes + binKey.size() + 3 + st.keys.size() * (1 + kMaxKeyChars));
    out.push_back(coop::net::kGarbageBinVersion);
    out.push_back(static_cast<uint8_t>(binKey.size()));
    for (wchar_t c : binKey) out.push_back(static_cast<uint8_t>(c & 0x7F));
    out.push_back(st.flags);
    out.push_back(static_cast<uint8_t>(st.keys.size() & 0xFF));
    out.push_back(static_cast<uint8_t>((st.keys.size() >> 8) & 0xFF));
    for (const std::wstring& k : st.keys) {
        if (k.empty() || k.size() > kMaxKeyChars) return {};
        out.push_back(static_cast<uint8_t>(k.size()));
        for (wchar_t c : k) out.push_back(static_cast<uint8_t>(c & 0x7F));
    }
    return out;
}

// Strict: every length is read from the body and must add up to it exactly.
bool Unpack(const std::vector<uint8_t>& b, Body& out, const char** why) {
    out = Body{};
    size_t o = 0;
    if (b.empty() || b[o++] != coop::net::kGarbageBinVersion) { *why = "a version this build does not know"; return false; }
    if (!ReadKey(b, o, out.binKey)) { *why = "a container key the body cannot hold"; return false; }
    if (o + 3 > b.size()) { *why = "shorter than its head"; return false; }
    out.flags = b[o++];
    if (out.flags & ~(coop::net::kGarbageBinCanHold | coop::net::kGarbageBinCanCollect)) {
        *why = "a flag outside the two";
        return false;
    }
    const size_t count = static_cast<size_t>(b[o]) | (static_cast<size_t>(b[o + 1]) << 8);
    o += 2;
    if (count > (b.size() - o) / 2) { *why = "a count the body cannot hold"; return false; }   // a key is 2 bytes at least
    out.keys.reserve(count);
    std::unordered_set<std::wstring> seen;
    seen.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        std::wstring k;
        if (!ReadKey(b, o, k)) { *why = "a listed key the body cannot hold"; return false; }
        if (k == out.binKey) { *why = "a container that lists itself"; return false; }
        if (!seen.insert(k).second) { *why = "a prop listed twice"; return false; }
        out.keys.push_back(std::move(k));
    }
    if (o != b.size()) { *why = "a count that does not add up to the body"; return false; }
    return true;
}

}  // namespace coop::garbage_bin_state
