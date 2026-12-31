// coop/session/player_prefs_wire_selftest.cpp -- the boot selftest of the player-choice receive checks, run once per
// process (shape: coop/creatures/kerfur_command_wire_selftest.cpp). Pure: no engine, no session. No honest run sends a
// byte too many or a flag of 2, so each way a packet is refused is asserted here from a stated input.

#include "coop/session/player_prefs_wire.h"

#include "coop/player/skin_registry.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <mutex>
#include <string>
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
const char* BuildMarkOf(const uint8_t* p, size_t n, Mode) { return n == 1 ? CheckBuildMark(p[0]) : "size"; }
// The row's tail has no Legacy mode, so the table's mode column does not reach it.
const char* RosterTailOf(const uint8_t* p, size_t n, Mode) { return CheckRosterTail(p, n); }

// A skin record written by hand, so a false layout can be stated: `actual` value bytes of 'a' behind a declared length.
Bytes Record(uint8_t backup, uint8_t tag, size_t declared, size_t actual) {
    Bytes b{backup, tag, static_cast<uint8_t>(declared)};
    b.insert(b.end(), actual, 'a');
    return b;
}

// A SkinChange: the slot and a record.
Bytes Skin(uint8_t slot, const Bytes& record) {
    Bytes b{slot};
    b.insert(b.end(), record.begin(), record.end());
    return b;
}

Bytes Longer(Bytes b) {
    b.push_back(0);
    return b;
}

Bytes Shorter(Bytes b) {
    b.pop_back();
    return b;
}

// A roster row's tail: nick of `nick` bytes, the skin record, the prefs byte, the colour field (its `has` byte given).
Bytes Tail(size_t nick, const Bytes& record, uint8_t prefs, uint8_t has = 0) {
    Bytes b{static_cast<uint8_t>(nick)};
    b.insert(b.end(), nick, 'n');
    b.insert(b.end(), record.begin(), record.end());
    b.push_back(prefs);
    b.insert(b.end(), {has, 0, 0, 0});
    return b;
}

// A server skin's id is taken from the host about itself alone.
int AsTakenCases(const char*& first, int& total) {
    const coop::net::SkinRecord server{2, coop::net::kSkinTagServer, std::string(32, 'i')};
    const coop::net::SkinRecord own{2, coop::net::kSkinTagOwn, {}};
    int pass = 0;
    const auto take = [&](const char* what, const coop::net::SkinRecord& got, const coop::net::SkinRecord& want) {
        ++total;
        if (got == want) ++pass;
        else if (!first) first = what;
    };
    take("a server skin of the host's stays", AsTaken(server, 0), server);
    take("a server skin said of a guest is its own", AsTaken(server, 1), own);
    take("a shipped skin of a guest stays", AsTaken({2, 0, {}}, 3), {2, 0, {}});
    return pass;
}

// One case of the judge: the bytes, the verdict, the bytes consumed, and what the record read is.
struct JudgeCase {
    const char* what;
    Bytes bytes;
    SkinVerdict want;
    size_t used;
    coop::net::SkinRecord record;
};

Bytes Named(uint8_t backup, const char* value) {
    Bytes b{backup, 1, static_cast<uint8_t>(std::strlen(value))};
    b.insert(b.end(), value, value + std::strlen(value));
    return b;
}

bool Same(const char* a, const char* b) { return a == nullptr || b == nullptr ? a == b : std::strcmp(a, b) == 0; }

}  // namespace

// A NickChange of slot 1 that says `len` bytes and carries `held`.
static Bytes NickOf(uint8_t len, size_t held) {
    Bytes b{1, len};
    b.insert(b.end(), held, 'n');
    return b;
}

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

            {"name: well-formed", CheckNick, E, {1, 3, 'A', 'n', 'n'}, nullptr},
            {"name: the longest", CheckNick, E, NickOf(80, 80), nullptr},
            {"name: past the cap", CheckNick, E, NickOf(81, 81), "length"},
            {"name: no bytes", CheckNick, E, {1, 0}, "length"},
            {"name: one byte long", CheckNick, E, NickOf(3, 4), "size"},
            {"name: one byte short", CheckNick, E, NickOf(3, 2), "size"},
            {"name: no length", CheckNick, E, {1}, "size"},
            {"name: empty", CheckNick, E, {}, "size"},
            {"name: slot 255", CheckNick, E, {255, 1, 'A'}, "slot"},
            {"name: legacy takes a byte more", CheckNick, L, NickOf(3, 4), nullptr},

            {"skin: a pak", CheckSkin, E, Skin(1, Record(2, 1, 3, 3)), nullptr},
            {"skin: a shipped one", CheckSkin, E, Skin(1, Record(2, 0, 0, 0)), nullptr},
            {"skin: nothing said", CheckSkin, E, Skin(1, Record(0, 0, 0, 0)), nullptr},
            {"skin: the longest value", CheckSkin, E, Skin(1, Record(1, 1, 48, 48)), nullptr},
            {"skin: one byte long", CheckSkin, E, Longer(Skin(1, Record(2, 1, 3, 3))), "size"},
            {"skin: one byte short", CheckSkin, E, Shorter(Skin(1, Record(2, 1, 3, 3))), "record"},
            {"skin: length 49", CheckSkin, E, Skin(1, Record(1, 1, 49, 49)), "record"},
            {"skin: length 255 with no value", CheckSkin, E, Skin(1, Record(1, 1, 255, 0)), "record"},
            {"skin: a server skin", CheckSkin, E, Skin(0, Record(1, 2, 32, 32)), nullptr},
            {"skin: an id of 31 bytes", CheckSkin, E, Skin(0, Record(1, 2, 31, 31)), "record"},
            {"skin: an id of 3 bytes", CheckSkin, E, Skin(1, Record(1, 2, 3, 3)), "record"},
            {"skin: backup 0 with a server skin", CheckSkin, E, Skin(0, Record(0, 2, 32, 32)), "record"},
            {"skin: an own file", CheckSkin, E, Skin(1, Record(1, 3, 0, 0)), nullptr},
            {"skin: an own file with a value", CheckSkin, E, Skin(1, Record(1, 3, 3, 3)), "record"},
            {"skin: backup 0 with an own file", CheckSkin, E, Skin(1, Record(0, 3, 0, 0)), "record"},
            {"skin: tag 4", CheckSkin, E, Skin(1, Record(1, 4, 0, 0)), "record"},
            {"skin: a value with tag 0", CheckSkin, E, Skin(1, Record(1, 0, 3, 3)), "record"},
            {"skin: tag 1 with no value", CheckSkin, E, Skin(1, Record(1, 1, 0, 0)), "record"},
            {"skin: backup 0 with a pak", CheckSkin, E, Skin(1, Record(0, 1, 3, 3)), "record"},
            {"skin: slot byte and half a record", CheckSkin, E, {1, 2, 0}, "size"},
            {"skin: empty", CheckSkin, E, {}, "size"},
            {"skin: slot 255", CheckSkin, E, Skin(255, Record(2, 0, 0, 0)), "slot"},
            {"skin: legacy takes a byte more", CheckSkin, L, Longer(Skin(1, Record(2, 1, 3, 3))), nullptr},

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

            {"build mark: unknown", BuildMarkOf, E, {0}, nullptr},
            {"build mark: signed", BuildMarkOf, E, {1}, nullptr},
            {"build mark: unsigned", BuildMarkOf, E, {2}, nullptr},
            {"build mark: 3", BuildMarkOf, E, {3}, "build"},
            {"build mark: 255", BuildMarkOf, E, {255}, "build"},

            {"row tail: a pak record", RosterTailOf, E, Tail(3, Record(2, 1, 4, 4), 0x05, 1), nullptr},
            {"row tail: a shipped record", RosterTailOf, E, Tail(3, Record(2, 0, 0, 0), 0x01), nullptr},
            {"row tail: an empty slot's", RosterTailOf, E, Tail(0, Record(0, 0, 0, 0), 0), nullptr},
            {"row tail: one byte long", RosterTailOf, E, Longer(Tail(3, Record(2, 0, 0, 0), 1)), "size"},
            {"row tail: one byte short", RosterTailOf, E, Shorter(Tail(3, Record(2, 0, 0, 0), 1)), "size"},
            {"row tail: the nick length lies", RosterTailOf, E, {200, 'n'}, "size"},
            {"row tail: the record's length lies", RosterTailOf, E, {0, 1, 1, 48, 'a', 0, 0, 0, 0, 0}, "record"},
            {"row tail: a server skin with no id", RosterTailOf, E, Tail(3, Record(2, 2, 0, 0), 1), "record"},
            {"row tail: an own file", RosterTailOf, E, Tail(3, Record(2, 3, 0, 0), 1), nullptr},
            {"row tail: empty", RosterTailOf, E, {}, "size"},
            {"row tail: an unknown prefs bit", RosterTailOf, E, Tail(3, Record(2, 0, 0, 0), 0x08), "unknown bits"},
            {"row tail: the hide-name bit", RosterTailOf, E, Tail(3, Record(2, 0, 0, 0), 0x02), "unknown bits"},
            {"row tail: the colour flag 2", RosterTailOf, E, Tail(3, Record(2, 0, 0, 0), 1, 2), "flag"},
        };
        int pass = 0;
        const char* firstFail = nullptr;
        for (const Case& c : cases) {
            const char* got = c.check(c.bytes.data(), c.bytes.size(), c.mode);
            if (Same(got, c.want)) ++pass;
            else if (!firstFail) firstFail = c.what;
        }
        // The judge: each form, each false content (read over, so what stands behind it is still found), a false
        // layout, and a number no build of today knows, which stands.
        const std::vector<JudgeCase> judged = {
            {"judge: nothing said", Record(0, 0, 0, 0), SkinVerdict::Good, 3, {}},
            {"judge: a shipped skin", Record(2, 0, 0, 0), SkinVerdict::Good, 3, {2, 0, ""}},
            {"judge: a pak", Named(2, "hl_einstein_v1sc"), SkinVerdict::Good, 19, {2, 1, "hl_einstein_v1sc"}},
            {"judge: a number this build does not know", Record(250, 0, 0, 0), SkinVerdict::Good, 3, {250, 0, ""}},
            {"judge: a server skin", Record(2, 2, 32, 32), SkinVerdict::Good, 35, {2, 2, std::string(32, 'a')}},
            {"judge: an own file", Record(2, 3, 0, 0), SkinVerdict::Good, 3, {2, 3, ""}},
            {"judge: no skin name", Named(2, "a b"), SkinVerdict::FalseContent, 6, {}},
            {"judge: a path", Named(2, "../x"), SkinVerdict::FalseContent, 7, {}},
            {"judge: a shipped name as a pak's", Named(2, "walter_v1sc"), SkinVerdict::FalseContent, 14, {}},
            {"judge: the stock body's name as a pak's", Named(2, "dr_kel"), SkinVerdict::FalseContent, 9, {}},
            {"judge: a skin file's name as a pak's", Named(2, "file-0123456789abcdef0123456789abcdef01234567"),
             SkinVerdict::FalseContent, 48, {}},
            {"judge: a skin file's name in capitals", Named(2, "FILE-0123456789ABCDEF0123456789ABCDEF01234567"),
             SkinVerdict::FalseContent, 48, {}},
            {"judge: a server skin's body name as a pak's", Named(2, "host-0123456789abcdef0123456789abcdef01234567"),
             SkinVerdict::FalseContent, 48, {}},
            {"judge: a false layout", Record(0, 1, 3, 3), SkinVerdict::FalseLayout, 0, {}},
            {"judge: nothing", {}, SkinVerdict::FalseLayout, 0, {}},
        };
        const uint32_t refused = RefusedSkinRecords();  // these cases are no records received: taken back below
        for (const JudgeCase& c : judged) {
            coop::net::SkinRecord record{9, 0, ""};
            size_t used = 99;
            const SkinVerdict got = JudgeSkinRecord(c.bytes.data(), c.bytes.size(), &record, &used);
            if (got == c.want && used == c.used && record == c.record) ++pass;
            else if (!firstFail) firstFail = c.what;
        }
        SetRefusedSkinRecords(refused);
        // The writer and the reader, there and back: every shipped number, a pak with the longest value, and tag 0 with
        // a value of its own, which is not written.
        int there = 0;
        std::vector<coop::net::SkinRecord> records = {
            {}, {1, 1, std::string(48, 'a')}, {200, 1, "a"}, {1, 2, std::string(32, '\x01')}, {1, 3, ""}};
        for (const coop::skins::ShippedSkin& s : coop::skins::ShippedSkins()) records.push_back({s.number, 0, ""});
        for (const coop::net::SkinRecord& r : records) {
            Bytes b;
            coop::net::AppendSkinRecord(b, r);
            coop::net::SkinRecord back{9, 0, ""};
            const bool ok = coop::net::ReadSkinRecord(b.data(), b.size(), &back) == b.size() && back == r;
            if (ok) ++there;
            else if (!firstFail) firstFail = "a record there and back";
        }
        Bytes unwritten;
        coop::net::AppendSkinRecord(unwritten, {2, 0, "x"});
        if (unwritten == Bytes{2, 0, 0}) ++pass;
        else if (!firstFail) firstFail = "a value with tag 0 is not written";
        int total = static_cast<int>(cases.size() + judged.size() + records.size()) + 1;
        pass += there;
        pass += AsTakenCases(firstFail, total);
        verdict = firstFail == nullptr;
        if (verdict) UE_LOGI("player_prefs_wire selftest: %d/%d PASS", pass, total);
        else UE_LOGE("player_prefs_wire selftest FAIL: %s (%d of %d passed)", firstFail, pass, total);
    });
    return verdict;
}

}  // namespace coop::player_prefs_wire
