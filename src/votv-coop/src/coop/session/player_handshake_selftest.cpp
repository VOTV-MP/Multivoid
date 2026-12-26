// coop/session/player_handshake_selftest.cpp -- the boot selftest of the player-choice builders: each real builder's bytes
// must pass its own receive check (coop/session/player_prefs_wire.h), so a check that is stricter than its builder shows at
// boot and not as a refused honest packet. The checks' own refusals are player_prefs_wire_selftest.cpp's. Pure: no engine,
// no session. One TU of the player_handshake module (see player_handshake_detail.h).

#include "coop/session/player_handshake.h"

#include "player_handshake_detail.h"

#include "coop/net/join_wire.h"
#include "coop/net/link_kind.h"
#include "coop/net/protocol.h"  // kMaxReliablePayload
#include "coop/player/nick_color.h"
#include "coop/player/roster_ledger.h"  // BuildMark
#include "coop/session/player_prefs_wire.h"
#include "coop/text/utf8_codec.h"  // kNickMaxBytes
#include "coop/version.h"          // kGameTarget
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace coop::player_handshake {
namespace {

namespace pw = coop::player_prefs_wire;

constexpr auto kUnsignedMark = static_cast<uint8_t>(coop::roster_ledger::BuildMark::Unsigned);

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

using coop::net::SkinRecord;

// The row's tail checked as the receiver checks it: the bytes after the fixed prefix.
const char* RowTailOf(const std::vector<uint8_t>& row, pw::RosterTail* at = nullptr) {
    if (row.size() < kRosterRowPrefixLen) return "size";
    return pw::CheckRosterTail(row.data() + kRosterRowPrefixLen, row.size() - kRosterRowPrefixLen, at);
}

struct Walked {
    bool ok = false;
    uint8_t prefs = 0xFF;
    uint8_t has = 0xFF;
};

// The Join as the host's gate walks it.
Walked Walk(const std::vector<uint8_t>& bytes) {
    Walked w;
    std::string game, nick, build;
    bool nickGiven = false;
    const uint8_t* sha = nullptr;
    w.ok = coop::net::ExtractJoinVersionFields(bytes.data(), bytes.size(), &game, &nick, &nickGiven, &sha, &build,
                                               &w.prefs, &w.has);
    return w;
}

// A record whose value no pak skin has: it is read over, and what stands behind it is still found. In the roster row
// that is the mute bit and the prefs, in the Join the "hide my name" choice.
void ExpectFalseContentReadOver(Tally& t, uint32_t colour) {
    const SkinRecord falseContent{2, 1, "a b"};
    const std::vector<uint8_t> row = BuildRosterRowPayload(1, 7, 1u, coop::net::LinkKind::Unknown, 12, 3,
                                                           kUnsignedMark, L"Ann", falseContent, pw::kRowPrefsBits, colour);
    pw::RosterTail at;
    t.Expect(RowTailOf(row, &at) == nullptr && row[kRosterRowPrefixLen + at.prefsAt] == pw::kRowPrefsBits,
             "behind a false record the row's mute bit is found");
    coop::net::JoinFields f;
    f.nick = "Ann";
    f.skin = falseContent;
    f.prefsFlags = pw::kJoinPrefsBits;
    f.colorCustom = true;
    f.game = coop::version::kGameTarget;
    const Walked w = Walk(coop::net::EncodeJoin(f));
    t.Expect(w.ok && w.prefs == pw::kJoinPrefsBits && w.has == 1,
             "behind a false record the Join's hide-name is found");
}

// The longest Join this build can send fits one reliable message: the longest nick, a pak name of the longest value
// behind a backup number, and a game target and a game build key past their caps, which the encoder cuts.
void ExpectWorstJoinFits(Tally& t) {
    coop::net::JoinFields f;
    f.nick = std::string(coop::text::kNickMaxBytes, 'n');
    f.skin = {255, 1, std::string(coop::net::kSkinValueMaxBytes, 'a')};
    f.prefsFlags = pw::kJoinPrefsBits;
    f.colorCustom = true;
    f.game = std::string(200, 'g');  // past their caps: the encoder cuts both
    f.gameBuild = std::string(200, 'k');
    const std::vector<uint8_t> bytes = coop::net::EncodeJoin(f);
    t.Expect(bytes.size() <= static_cast<size_t>(coop::net::kMaxReliablePayload),
             "the longest Join fits a reliable message");
    t.Expect(Walk(bytes).ok, "the longest Join walks");
}

// Every cut of a good Join and of a good row tail is refused, and every single changed byte is either refused or read
// inside the bytes given.
void ExpectCutsRefused(Tally& t, uint32_t colour) {
    coop::net::JoinFields f;
    f.nick = "Ann";
    f.skin = {2, 1, "hl_einstein_v1sc"};
    f.game = coop::version::kGameTarget;
    f.gameBuild = "1.2.3";
    const std::vector<uint8_t> join = coop::net::EncodeJoin(f);
    const std::vector<uint8_t> row =
        BuildRosterRowPayload(1, 7, 1u, coop::net::LinkKind::Unknown, 12, 3, kUnsignedMark, L"Ann", f.skin, 0x01,
                              colour);
    const std::vector<uint8_t> tail(row.begin() + kRosterRowPrefixLen, row.end());
    bool cuts = true;
    for (size_t n = 0; n < join.size(); ++n) cuts = cuts && !Walk({join.begin(), join.begin() + n}).ok;
    for (size_t n = 0; n < tail.size(); ++n) cuts = cuts && pw::CheckRosterTail(tail.data(), n) != nullptr;
    t.Expect(cuts, "every cut of a Join and of a row tail is refused");
    bool inside = true;
    for (const uint8_t value : {uint8_t{0}, uint8_t{1}, uint8_t{2}, uint8_t{48}, uint8_t{49}, uint8_t{255}}) {
        for (size_t i = 0; i < join.size(); ++i) {
            std::vector<uint8_t> changed = join;
            changed[i] = value;
            Walk(changed);
        }
        for (size_t i = 0; i < tail.size(); ++i) {
            std::vector<uint8_t> changed = tail;
            changed[i] = value;
            pw::RosterTail at;
            if (pw::CheckRosterTail(changed.data(), changed.size(), &at) == nullptr)
                inside = inside && at.recordAt < at.prefsAt && at.prefsAt + 5 == changed.size();
        }
    }
    t.Expect(inside, "a changed byte never moves a row's fields outside its tail");
}

}  // namespace

bool RunBuilderRoundTripSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        Tally t;
        const uint8_t slots[] = {0, 1, 15};
        const uint32_t colors[] = {0u, coop::nick_color::Pack(1, 2, 3), coop::nick_color::Pack(255, 255, 255)};
        // Nothing said, a shipped skin, and a pak's name at the wire's cap and past it: the writer caps it, so the
        // frame stays exact.
        const std::vector<SkinRecord> skins = {{},
                                               {2, 0, ""},
                                               {1, 1, std::string(coop::net::kSkinValueMaxBytes, 'a')},
                                               {1, 1, std::string(100, 'a')}};
        for (const uint8_t slot : slots) {
            for (const SkinRecord& record : skins) {
                const std::vector<uint8_t> p = BuildSkinChangePayload(slot, record);
                t.Expect(pw::CheckSkin(p.data(), p.size()) == nullptr, "SkinChange builder passes CheckSkin");
            }
            for (const bool visible : {false, true}) {
                const std::vector<uint8_t> p = BuildNameplateChangePayload(slot, visible);
                t.Expect(pw::CheckNameplate(p.data(), p.size()) == nullptr, "NameplateChange builder passes CheckNameplate");
            }
            for (const std::wstring& name : {std::wstring(L"Ann"), std::wstring(kNickMaxChars, L'\x65E5'), std::wstring(200, L'n')}) {
                const std::vector<uint8_t> p = BuildNickChangePayload(slot, name);
                t.Expect(pw::CheckNick(p.data(), p.size()) == nullptr, "NickChange builder passes CheckNick");
            }
            for (const uint32_t packed : colors) {
                const std::vector<uint8_t> p = BuildNickColorChangePayload(slot, packed);
                t.Expect(pw::CheckNickColor(p.data(), p.size()) == nullptr, "NickColorChange builder passes CheckNickColor");
                const std::vector<uint8_t> row =
                    BuildRosterRowPayload(slot, 7, 0x01020304u, coop::net::LinkKind::Unknown, 12, 3, kUnsignedMark, L"Ann",
                                          {2, 0, ""}, pw::kRowPrefsBits, packed);
                t.Expect(RowTailOf(row) == nullptr, "an occupied row passes CheckRosterTail");
                t.Expect(row[11] == kUnsignedMark && pw::CheckBuildMark(row[11]) == nullptr, "the row carries its build mark");
            }
            // The row a client reads to learn of a departure, and a row whose nick and skin are past their caps.
            const std::vector<uint8_t> empty =
                BuildRosterRowPayload(slot, 0, 0, coop::net::LinkKind::Unknown, -1, 0, 0, L"", {}, 0, 0u);
            t.Expect(RowTailOf(empty) == nullptr, "the empty-slot row passes CheckRosterTail");
            t.Expect(RowTailOf(BuildRosterRowPayload(slot, 9, 0, coop::net::LinkKind::Unknown, 40, 1, kUnsignedMark,
                                                     std::wstring(100, L'n'), skins.back(), 0x01, colors[1])) == nullptr,
                     "a row with a nick and a skin past their caps passes CheckRosterTail");
        }
        // The Join, through its one encoder and the walker the host's gate reads it with.
        for (const bool custom : {false, true}) {
            coop::net::JoinFields f;
            f.eid = 0x01020304u;
            f.nick = "Ann";
            f.skin = {2, 0, ""};
            f.prefsFlags = pw::kJoinPrefsBits;
            f.colorCustom = custom;
            f.colorR = 9;
            f.game = "0.9.0n";
            f.gameBuild = "1.2.3";
            const std::vector<uint8_t> bytes = coop::net::EncodeJoin(f);
            std::string game, nick, build;
            bool nickGiven = false;
            const uint8_t* sha = nullptr;
            uint8_t prefs = 0xFF, has = 0xFF;
            const bool walked = coop::net::ExtractJoinVersionFields(bytes.data(), bytes.size(), &game, &nick, &nickGiven, &sha,
                                                                    &build, &prefs, &has);
            t.Expect(walked, "a Join from EncodeJoin walks");
            t.Expect(pw::CheckJoinPrefsByte(prefs) == nullptr, "the Join's prefs byte passes CheckJoinPrefsByte");
            t.Expect(pw::CheckColorHas(has) == nullptr && has == (custom ? 1 : 0), "the Join's colour flag passes CheckColorHas");
        }
        ExpectFalseContentReadOver(t, colors[1]);
        ExpectWorstJoinFits(t);
        ExpectCutsRefused(t, colors[1]);
        verdict = t.firstFail == nullptr;
        if (verdict) UE_LOGI("player_handshake builders selftest: %d/%d PASS", t.pass, t.total);
        else UE_LOGE("player_handshake builders selftest FAIL: %s (%d of %d passed)", t.firstFail, t.pass, t.total);
    });
    return verdict;
}

}  // namespace coop::player_handshake
