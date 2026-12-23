// coop/session/player_handshake_selftest.cpp -- the boot selftest of the player-choice builders: each real builder's bytes
// must pass its own receive check (coop/session/player_prefs_wire.h), so a check that is stricter than its builder shows at
// boot and not as a refused honest packet. The checks' own refusals are player_prefs_wire_selftest.cpp's. Pure: no engine,
// no session. One TU of the player_handshake module (see player_handshake_detail.h).

#include "coop/session/player_handshake.h"

#include "player_handshake_detail.h"

#include "coop/net/join_wire.h"
#include "coop/net/link_kind.h"
#include "coop/player/nick_color.h"
#include "coop/session/player_prefs_wire.h"
#include "ue_wrap/core/log.h"

#include <mutex>
#include <string>
#include <vector>

namespace coop::player_handshake {
namespace {

namespace pw = coop::player_prefs_wire;

struct Tally {
    int total = 0;
    int pass = 0;
    const char* firstFail = nullptr;
    void Expect(bool ok, const char* what) {
        ++total;
        if (ok) ++pass;
        else if (!firstFail) firstFail = what;
    }
};

// The row's tail checked as the receiver checks it: the bytes after the fixed prefix.
const char* RowTailOf(const std::vector<uint8_t>& row) {
    if (row.size() < kRosterRowPrefixLen) return "size";
    return pw::CheckRosterTail(row.data() + kRosterRowPrefixLen, row.size() - kRosterRowPrefixLen);
}

}  // namespace

bool RunBuilderRoundTripSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        Tally t;
        const uint8_t slots[] = {0, 1, 15};
        const uint32_t colors[] = {0u, coop::nick_color::Pack(1, 2, 3), coop::nick_color::Pack(255, 255, 255)};
        // A name past the wire's cap: the builder caps it, so the frame stays exact.
        const std::vector<std::string> skins = {"", "kerfur_omega", std::string(pw::kMaxSkinNameBytes, 'a'),
                                                std::string(100, 'a')};
        for (const uint8_t slot : slots) {
            for (const std::string& name : skins) {
                const std::vector<uint8_t> p = BuildSkinChangePayload(slot, name);
                t.Expect(pw::CheckSkin(p.data(), p.size()) == nullptr, "SkinChange builder passes CheckSkin");
            }
            for (const bool visible : {false, true}) {
                const std::vector<uint8_t> p = BuildNameplateChangePayload(slot, visible);
                t.Expect(pw::CheckNameplate(p.data(), p.size()) == nullptr, "NameplateChange builder passes CheckNameplate");
            }
            for (const uint32_t packed : colors) {
                const std::vector<uint8_t> p = BuildNickColorChangePayload(slot, packed);
                t.Expect(pw::CheckNickColor(p.data(), p.size()) == nullptr, "NickColorChange builder passes CheckNickColor");
                const std::vector<uint8_t> row = BuildRosterRowPayload(slot, 7, 0x01020304u, coop::net::LinkKind::Unknown, 12,
                                                                       3, L"Ann", "kerfur_omega", pw::kRowPrefsBits, packed);
                t.Expect(RowTailOf(row) == nullptr, "an occupied row passes CheckRosterTail");
            }
            // The row a client reads to learn of a departure, and a row whose nick and skin are past their caps.
            t.Expect(RowTailOf(BuildRosterRowPayload(slot, 0, 0, coop::net::LinkKind::Unknown, -1, 0, L"", "", 0, 0u)) == nullptr,
                     "the empty-slot row passes CheckRosterTail");
            t.Expect(RowTailOf(BuildRosterRowPayload(slot, 9, 0, coop::net::LinkKind::Unknown, 40, 1, std::wstring(100, L'n'),
                                                     std::string(100, 'a'), 0x01, colors[1])) == nullptr,
                     "a row with a nick and a skin past their caps passes CheckRosterTail");
        }
        // The Join, through its one encoder and the walker the host's gate reads it with.
        for (const bool custom : {false, true}) {
            coop::net::JoinFields f;
            f.eid = 0x01020304u;
            f.nick = "Ann";
            f.skin = "kerfur_omega";
            f.prefsFlags = pw::kJoinPrefsBits;
            f.colorCustom = custom;
            f.colorR = 9;
            f.game = "0.9.0n";
            f.gameBuild = "1.2.3";
            const std::vector<uint8_t> bytes = coop::net::EncodeJoin(f);
            std::string game, nick, build;
            bool nickGiven = false, official = false;
            const uint8_t* sha = nullptr;
            uint8_t prefs = 0xFF, has = 0xFF;
            const bool walked = coop::net::ExtractJoinVersionFields(bytes.data(), bytes.size(), &game, &nick, &nickGiven, &sha,
                                                                    &official, &build, &prefs, &has);
            t.Expect(walked, "a Join from EncodeJoin walks");
            t.Expect(pw::CheckJoinPrefsByte(prefs) == nullptr, "the Join's prefs byte passes CheckJoinPrefsByte");
            t.Expect(pw::CheckColorHas(has) == nullptr && has == (custom ? 1 : 0), "the Join's colour flag passes CheckColorHas");
        }
        verdict = t.firstFail == nullptr;
        if (verdict) UE_LOGI("player_handshake builders selftest: %d/%d PASS", t.pass, t.total);
        else UE_LOGE("player_handshake builders selftest FAIL: %s (%d of %d passed)", t.firstFail, t.pass, t.total);
    });
    return verdict;
}

}  // namespace coop::player_handshake
