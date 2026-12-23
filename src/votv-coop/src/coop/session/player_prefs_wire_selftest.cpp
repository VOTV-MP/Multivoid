// coop/session/player_prefs_wire_selftest.cpp -- the boot selftest of the player-choice receive checks, run once per
// process (shape: coop/creatures/kerfur_command_wire_selftest.cpp). Pure: no engine, no session. No honest run sends a
// byte too many or a flag of 2, so each way a packet is refused is asserted here from a stated input.

#include "coop/session/player_prefs_wire.h"

#include "ue_wrap/core/log.h"

#include <cstring>
#include <mutex>
#include <vector>

namespace coop::player_prefs_wire {
namespace {

using Bytes = std::vector<uint8_t>;

// One table row: a check run on bytes, the reason it must give (nullptr = good), and the case's name.
struct Case {
    const char* what;
    const char* (*check)(const uint8_t*, size_t, Mode);
    Mode mode;
    Bytes bytes;
    const char* want;
};

const char* PrefsByteOf(const uint8_t* p, size_t n, Mode mode) { return n == 1 ? CheckJoinPrefsByte(p[0], mode) : "size"; }
const char* RowPrefsByteOf(const uint8_t* p, size_t n, Mode) { return n == 1 ? CheckRowPrefsByte(p[0]) : "size"; }
const char* ColorHasOf(const uint8_t* p, size_t n, Mode mode) { return n == 1 ? CheckColorHas(p[0], mode) : "size"; }
// The row's tail has no Legacy mode, so the table's mode column does not reach it.
const char* RosterTailOf(const uint8_t* p, size_t n, Mode) { return CheckRosterTail(p, n); }

Bytes Skin(uint8_t slot, size_t declared, size_t actual) {
    Bytes b{slot, static_cast<uint8_t>(declared)};
    b.insert(b.end(), actual, 'a');
    return b;
}

// A roster row's tail: nick of `nick` bytes, skin of `skin` bytes, the prefs byte, the colour field (its `has` byte given).
Bytes Tail(size_t nick, size_t skin, uint8_t prefs, uint8_t has = 0) {
    Bytes b{static_cast<uint8_t>(nick)};
    b.insert(b.end(), nick, 'n');
    b.push_back(static_cast<uint8_t>(skin));
    b.insert(b.end(), skin, 's');
    b.push_back(prefs);
    b.insert(b.end(), {has, 0, 0, 0});
    return b;
}

bool Same(const char* a, const char* b) { return a == nullptr || b == nullptr ? a == b : std::strcmp(a, b) == 0; }

}  // namespace

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        const Mode E = Mode::Exact;
        const Mode L = Mode::Legacy;
        Bytes plateLong = {1, 1, 0};
        std::vector<Case> cases = {
            {"nameplate: well-formed visible", CheckNameplate, E, {1, 1}, nullptr},
            {"nameplate: well-formed hidden, the last slot", CheckNameplate, E, {15, 0}, nullptr},
            {"nameplate: one byte long", CheckNameplate, E, plateLong, "size"},
            {"nameplate: one byte short", CheckNameplate, E, {1}, "size"},
            {"nameplate: empty", CheckNameplate, E, {}, "size"},
            {"nameplate: flag 2", CheckNameplate, E, {1, 2}, "flag"},
            {"nameplate: slot 16", CheckNameplate, E, {16, 1}, "slot"},
            {"nameplate: slot 255", CheckNameplate, E, {255, 1}, "slot"},
            {"nameplate: legacy takes a byte more", CheckNameplate, L, plateLong, nullptr},
            {"nameplate: legacy takes flag 2", CheckNameplate, L, {1, 2}, nullptr},
            {"nameplate: legacy still wants two bytes", CheckNameplate, L, {1}, "size"},

            {"colour: well-formed custom", CheckNickColor, E, {2, 1, 9, 8, 7}, nullptr},
            {"colour: well-formed default", CheckNickColor, E, {2, 0, 0, 0, 0}, nullptr},
            {"colour: one byte long", CheckNickColor, E, {2, 1, 9, 8, 7, 0}, "size"},
            {"colour: one byte short", CheckNickColor, E, {2, 1, 9, 8}, "size"},
            {"colour: flag 2", CheckNickColor, E, {2, 2, 9, 8, 7}, "flag"},
            {"colour: slot 255", CheckNickColor, E, {255, 1, 9, 8, 7}, "slot"},
            {"colour: legacy takes a byte more", CheckNickColor, L, {2, 1, 9, 8, 7, 0}, nullptr},
            {"colour: legacy takes flag 2", CheckNickColor, L, {2, 2, 9, 8, 7}, nullptr},

            {"skin: well-formed", CheckSkin, E, Skin(1, 3, 3), nullptr},
            {"skin: the longest name", CheckSkin, E, Skin(1, kMaxSkinNameBytes, kMaxSkinNameBytes), nullptr},
            {"skin: an empty name is the registry's to refuse", CheckSkin, E, Skin(1, 0, 0), nullptr},
            {"skin: one byte long", CheckSkin, E, Skin(1, 3, 4), "name length"},
            {"skin: one byte short", CheckSkin, E, Skin(1, 3, 2), "name length"},
            {"skin: length 49", CheckSkin, E, Skin(1, kMaxSkinNameBytes + 1, kMaxSkinNameBytes + 1), "name length"},
            {"skin: length 255 with no name", CheckSkin, E, Skin(1, 255, 0), "name length"},
            {"skin: slot byte only", CheckSkin, E, {1}, "size"},
            {"skin: empty", CheckSkin, E, {}, "size"},
            {"skin: slot 255", CheckSkin, E, Skin(255, 3, 3), "slot"},
            {"skin: legacy takes a byte more", CheckSkin, L, Skin(1, 3, 4), nullptr},

            {"prefs byte: none", PrefsByteOf, E, {0x00}, nullptr},
            {"prefs byte: visible and hide-name", PrefsByteOf, E, {0x03}, nullptr},
            {"prefs byte: 0x04", PrefsByteOf, E, {0x04}, "unknown bits"},
            {"prefs byte: 0x80", PrefsByteOf, E, {0x80}, "unknown bits"},
            {"prefs byte: 0x81", PrefsByteOf, E, {0x81}, "unknown bits"},
            {"prefs byte: legacy takes 0x80", PrefsByteOf, L, {0x80}, nullptr},

            {"row prefs byte: visible and muted", RowPrefsByteOf, E, {0x05}, nullptr},
            {"row prefs byte: muted, plate hidden", RowPrefsByteOf, E, {0x04}, nullptr},
            {"row prefs byte: the Join's hide-name", RowPrefsByteOf, E, {0x02}, "unknown bits"},
            {"row prefs byte: 0x08", RowPrefsByteOf, E, {0x08}, "unknown bits"},

            {"colour has: 0", ColorHasOf, E, {0}, nullptr},
            {"colour has: 1", ColorHasOf, E, {1}, nullptr},
            {"colour has: 2", ColorHasOf, E, {2}, "flag"},
            {"colour has: 255", ColorHasOf, E, {255}, "flag"},
            {"colour has: legacy takes 2", ColorHasOf, L, {2}, nullptr},

            {"row tail: empty nick and skin", RosterTailOf, E, Tail(0, 0, 1), nullptr},
            {"row tail: a nick and a skin", RosterTailOf, E, Tail(5, 12, 5), nullptr},
            {"row tail: a custom colour", RosterTailOf, E, Tail(5, 12, 5, 1), nullptr},
            {"row tail: one byte long", RosterTailOf, E, [] { Bytes b = Tail(5, 12, 1); b.push_back(0); return b; }(), "size"},
            {"row tail: one byte short", RosterTailOf, E, [] { Bytes b = Tail(5, 12, 1); b.pop_back(); return b; }(), "size"},
            {"row tail: a nick length past the row", RosterTailOf, E, {200, 'a'}, "size"},
            {"row tail: prefs hide-name", RosterTailOf, E, Tail(5, 12, 0x02), "unknown bits"},
            {"row tail: colour flag 2", RosterTailOf, E, Tail(5, 12, 1, 2), "flag"},
            {"row tail: colour flag 255", RosterTailOf, E, Tail(0, 0, 1, 255), "flag"},
        };
        int pass = 0;
        const char* firstFail = nullptr;
        for (const Case& c : cases) {
            const char* got = c.check(c.bytes.data(), c.bytes.size(), c.mode);
            if (Same(got, c.want)) ++pass;
            else if (!firstFail) firstFail = c.what;
        }
        verdict = firstFail == nullptr;
        if (verdict) UE_LOGI("player_prefs_wire selftest: %d/%d PASS", pass, static_cast<int>(cases.size()));
        else UE_LOGE("player_prefs_wire selftest FAIL: %s (%d of %d passed)", firstFail, pass, static_cast<int>(cases.size()));
    });
    return verdict;
}

}  // namespace coop::player_prefs_wire
