// coop/interactables/garbage_bin_state.cpp -- see coop/interactables/garbage_bin_state.h.

#include "coop/interactables/garbage_bin_state.h"

#include <cmath>
#include <cstring>
#include <unordered_set>
#include <utility>

namespace coop::garbage_bin_state {
namespace {

constexpr size_t kHeadBytes = 2;   // version, key length
constexpr size_t kPlaceBytes = 1 + 3 * sizeof(float) + 3 * sizeof(int16_t);   // placed, location, rotation
constexpr float  kAngleSteps = 65536.f / 360.f;

int16_t PackAngle(float deg) {
    // Wraps by construction: 360 degrees is 65536 steps, and the cast keeps the low 16 bits.
    return static_cast<int16_t>(static_cast<uint16_t>(static_cast<int32_t>(std::lround(deg * kAngleSteps)) & 0xFFFF));
}

void PutPlace(std::vector<uint8_t>& out, const Place& at) {
    float loc[3] = {};
    int16_t rot[3] = {};
    if (at.placed) {
        loc[0] = at.loc.X, loc[1] = at.loc.Y, loc[2] = at.loc.Z;
        rot[0] = PackAngle(at.rot.Pitch), rot[1] = PackAngle(at.rot.Yaw), rot[2] = PackAngle(at.rot.Roll);
    }
    uint8_t bytes[kPlaceBytes];
    bytes[0] = at.placed ? 1 : 0;
    std::memcpy(bytes + 1, loc, sizeof(loc));
    std::memcpy(bytes + 1 + sizeof(loc), rot, sizeof(rot));
    out.insert(out.end(), bytes, bytes + kPlaceBytes);
}

// The place of one entry; false with `why` set for one the body cannot hold, a placed byte outside 0 and 1, or a
// location not finite or past the bound.
bool ReadPlace(const std::vector<uint8_t>& b, size_t& o, Place& out, const char** why) {
    if (b.size() - o < kPlaceBytes) { *why = "a listed prop without its place"; return false; }
    if (b[o] > 1) { *why = "a placed byte outside 0 and 1"; return false; }
    float loc[3];
    int16_t rot[3];
    std::memcpy(loc, b.data() + o + 1, sizeof(loc));
    std::memcpy(rot, b.data() + o + 1 + sizeof(loc), sizeof(rot));
    out.placed = b[o] != 0;
    out.loc = ue_wrap::FVector{loc[0], loc[1], loc[2]};
    out.rot = ue_wrap::FRotator{static_cast<float>(rot[0]) / kAngleSteps, static_cast<float>(rot[1]) / kAngleSteps,
                                static_cast<float>(rot[2]) / kAngleSteps};
    if (!Fits(out)) { *why = "a place not finite or past the bound"; return false; }
    o += kPlaceBytes;
    return true;
}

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

bool Fits(const Place& at) {
    for (const float v : {at.loc.X, at.loc.Y, at.loc.Z})
        if (!(std::fabs(v) <= coop::net::kGarbageBinPlaceBoundCm)) return false;   // false for a NaN too
    return std::isfinite(at.rot.Pitch) && std::isfinite(at.rot.Yaw) && std::isfinite(at.rot.Roll);
}

// Empty when the state cannot be said: a key past what a body carries, or a count past a u16.
std::vector<uint8_t> Pack(const std::wstring& binKey, const State& st) {
    if (binKey.empty() || binKey.size() > kMaxKeyChars || st.keys.size() > 0xFFFF) return {};
    std::vector<uint8_t> out;
    out.reserve(kHeadBytes + binKey.size() + 3 + st.keys.size() * (1 + kMaxKeyChars + kPlaceBytes));
    out.push_back(coop::net::kGarbageBinVersion);
    out.push_back(static_cast<uint8_t>(binKey.size()));
    for (wchar_t c : binKey) out.push_back(static_cast<uint8_t>(c & 0x7F));
    out.push_back(st.flags);
    out.push_back(static_cast<uint8_t>(st.keys.size() & 0xFF));
    out.push_back(static_cast<uint8_t>((st.keys.size() >> 8) & 0xFF));
    for (size_t i = 0; i < st.keys.size(); ++i) {
        const std::wstring& k = st.keys[i];
        if (k.empty() || k.size() > kMaxKeyChars) return {};
        out.push_back(static_cast<uint8_t>(k.size()));
        for (wchar_t c : k) out.push_back(static_cast<uint8_t>(c & 0x7F));
        PutPlace(out, i < st.places.size() ? st.places[i] : Place{});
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
    // An entry is a key of 2 bytes at least and its place.
    if (count > (b.size() - o) / (2 + kPlaceBytes)) { *why = "a count the body cannot hold"; return false; }
    out.keys.reserve(count);
    out.places.reserve(count);
    std::unordered_set<std::wstring> seen;
    seen.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        std::wstring k;
        if (!ReadKey(b, o, k)) { *why = "a listed key the body cannot hold"; return false; }
        if (k == out.binKey) { *why = "a container that lists itself"; return false; }
        if (!seen.insert(k).second) { *why = "a prop listed twice"; return false; }
        Place at;
        if (!ReadPlace(b, o, at, why)) return false;
        out.keys.push_back(std::move(k));
        out.places.push_back(at);
    }
    if (o != b.size()) { *why = "a count that does not add up to the body"; return false; }
    return true;
}

}  // namespace coop::garbage_bin_state
