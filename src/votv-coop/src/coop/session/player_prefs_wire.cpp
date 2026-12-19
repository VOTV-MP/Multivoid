// coop/session/player_prefs_wire.cpp -- see coop/session/player_prefs_wire.h.

#include "coop/session/player_prefs_wire.h"

namespace coop::player_prefs_wire {
namespace {

// The part every fixed-size player-choice packet shares: its length, then its slot byte, then its 0-or-1 flag byte (at
// offset 1).
const char* CheckFixed(const uint8_t* p, size_t n, size_t want) {
    if (n != want) return "size";
    if (p[0] >= coop::players::kMaxPeers) return "slot";
    if (p[1] > 1) return "flag";
    return nullptr;
}

}  // namespace

const char* CheckNameplate(const uint8_t* p, size_t n) { return CheckFixed(p, n, kNameplateBytes); }

const char* CheckNickColor(const uint8_t* p, size_t n) { return CheckFixed(p, n, kNickColorBytes); }

const char* CheckSkin(const uint8_t* p, size_t n) {
    if (n < 2) return "size";
    if (p[0] >= coop::players::kMaxPeers) return "slot";
    const size_t len = p[1];
    if (len > kMaxSkinNameBytes || n != 2 + len) return "name length";
    return nullptr;
}

const char* CheckPrefsByte(uint8_t b) {
    if ((b & static_cast<uint8_t>(~kPrefKnownBits)) != 0) return "unknown bits";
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
    return CheckPrefsByte(p[off]);
}

}  // namespace coop::player_prefs_wire
