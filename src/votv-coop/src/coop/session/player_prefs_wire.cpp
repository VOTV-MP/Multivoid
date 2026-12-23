// coop/session/player_prefs_wire.cpp -- see coop/session/player_prefs_wire.h.

#include "coop/session/player_prefs_wire.h"

namespace coop::player_prefs_wire {
namespace {

// The part every fixed-size player-choice packet shares: its length, then its slot byte. `flagAt` is the offset of the
// 0-or-1 flag byte.
const char* CheckFixed(const uint8_t* p, size_t n, size_t want, size_t flagAt, Mode mode) {
    if (mode == Mode::Legacy ? n < want : n != want) return "size";
    if (p[0] >= coop::players::kMaxPeers) return "slot";
    if (mode == Mode::Exact && p[flagAt] > 1) return "flag";
    return nullptr;
}

}  // namespace

const char* CheckNameplate(const uint8_t* p, size_t n, Mode mode) {
    return CheckFixed(p, n, kNameplateBytes, 1, mode);
}

const char* CheckNickColor(const uint8_t* p, size_t n, Mode mode) {
    return CheckFixed(p, n, kNickColorBytes, 1, mode);
}

const char* CheckSkin(const uint8_t* p, size_t n, Mode mode) {
    if (n < 2) return "size";
    if (p[0] >= coop::players::kMaxPeers) return "slot";
    if (mode == Mode::Legacy) return nullptr;
    const size_t len = p[1];
    if (len > kMaxSkinNameBytes || n != 2 + len) return "name length";
    return nullptr;
}

const char* CheckJoinPrefsByte(uint8_t b, Mode mode) {
    if (mode == Mode::Exact && (b & static_cast<uint8_t>(~kJoinPrefsBits)) != 0) return "unknown bits";
    return nullptr;
}

const char* CheckRowPrefsByte(uint8_t b) {
    return (b & static_cast<uint8_t>(~kRowPrefsBits)) != 0 ? "unknown bits" : nullptr;
}

const char* CheckColorHas(uint8_t b, Mode mode) {
    if (mode == Mode::Exact && b > 1) return "flag";
    return nullptr;
}

const char* CheckRosterTail(const uint8_t* p, size_t n) {
    size_t off = 0;
    // [u8 len][bytes], twice: the nick, then the skin.
    for (int field = 0; field < 2; ++field) {
        if (off + 1 > n || off + 1 + p[off] > n) return "size";
        off += 1 + p[off];
    }
    // [u8 prefs][u8 has][r][g][b]
    constexpr size_t kTail = 1 + 4;
    if (off + kTail != n) return "size";
    if (const char* why = CheckRowPrefsByte(p[off])) return why;
    return CheckColorHas(p[off + 1]);
}

}  // namespace coop::player_prefs_wire
