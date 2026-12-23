// coop/moderation/ban_list_selftest.cpp -- the un-gated selftest of ban_list's file codec, address
// rule and address index, and of moderation's address state, run once per session start. In memory
// only: the live store may hold the previous server's file, so these cases go through the pure
// functions and never through it.

#include "coop/moderation/ban_list.h"
#include "coop/moderation/moderation.h"

#include "ue_wrap/core/log.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::ban_list {
namespace {

constexpr const char* kIdA = "0123456789abcdef0123456789abcdef";
constexpr const char* kIdB = "fedcba9876543210fedcba9876543210";
constexpr const char* kIdC = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr const char* kIdD = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
// The makers: two guests. The host's mark is the empty maker.
constexpr const char* kGuestA = "1111111111111111111111111111111a";
constexpr const char* kGuestB = "2222222222222222222222222222222b";
using coop::moderation::RecordWrite;

Entry Make(const char* id, const char* nick, const char* address, const char* reason, long long when,
           const char* by = "") {
    Entry e;
    std::snprintf(e.by, sizeof(e.by), "%s", by);
    std::snprintf(e.id, sizeof(e.id), "%s", id);
    std::snprintf(e.nick, sizeof(e.nick), "%s", nick);
    std::snprintf(e.address, sizeof(e.address), "%s", address);
    std::snprintf(e.reason, sizeof(e.reason), "%s", reason);
    e.bannedUnix = when;
    return e;
}

bool Same(const Entry& a, const Entry& b) {
    return std::strcmp(a.id, b.id) == 0 && std::strcmp(a.nick, b.nick) == 0 &&
           std::strcmp(a.address, b.address) == 0 && std::strcmp(a.reason, b.reason) == 0 &&
           a.bannedUnix == b.bannedUnix && std::strcmp(a.by, b.by) == 0;
}

std::string Rec(const char* id, const std::string& fields) {
    return std::string("{\"id\": \"") + id + "\"" + fields + "}";
}

std::string Doc(const std::vector<std::string>& recs) {
    std::string s = "{\"bans\": [";
    for (size_t i = 0; i < recs.size(); ++i) s += (i ? ", " : "") + recs[i];
    return s + "]}";
}

}  // namespace

bool RunSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("ban_list selftest FAIL: %s", what);
    };

    // 1. Serialize then parse: three records come back exactly.
    {
        const std::vector<Entry> in = {
            Make(kIdA, "Alice", "10.0.0.5", "spam", 1700000001),
            Make(kIdB, "Bob", "", "", 1700000002, kGuestA),
            Make(kIdC, "Cy", "2001:db8::7", "griefing", 1700000003),
        };
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = -1;
        const bool ok = ParseBans(SerializeBans(in), &out, &problems, &skipped);
        check(ok && skipped == 0 && problems.empty() && out.size() == 3, "a serialized list parses whole");
        check(out.size() == 3 && Same(out[0], in[0]) && Same(out[1], in[1]) && Same(out[2], in[2]),
              "the three records round-trip exactly");
    }

    // 2. A record failing a field check is skipped and counted; the others load.
    {
        const std::string text = Doc({
            Rec(kIdA, ", \"name\": \"ok\", \"since\": 5"),
            Rec("not-hex-not-hex-not-hex-not-hex!", ""),
            Rec(kIdB, ", \"name\": 42"),
            Rec(kIdC, ", \"since\": \"yesterday\""),
            Rec(kIdD, ""),
        });
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = -1;
        const bool ok = ParseBans(text, &out, &problems, &skipped);
        check(ok && skipped == 3 && problems.size() == 3, "a non-hex id, a numeric name and a string time are skipped");
        check(out.size() == 2 && std::strcmp(out[0].id, kIdA) == 0 && out[0].bannedUnix == 5 &&
                  std::strcmp(out[1].id, kIdD) == 0,
              "and the records beside them load");
        check(!problems.empty() && problems[0] == "record 1 skipped (id)", "the problem line names the record and the field");
    }

    // 3. An upper-case id loads lower-cased.
    {
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = -1;
        const bool ok = ParseBans(Doc({Rec("0123456789ABCDEF0123456789ABCDEF", "")}), &out, &problems, &skipped);
        check(ok && skipped == 0 && out.size() == 1 && std::strcmp(out[0].id, kIdA) == 0,
              "an upper-case id is lower-cased");
    }

    // 4. A repeated id keeps the later record and is not a skip.
    {
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = -1;
        const bool ok = ParseBans(
            Doc({Rec(kIdA, ", \"reason\": \"first\""), Rec(kIdB, ""), Rec(kIdA, ", \"reason\": \"second\"")}),
            &out, &problems, &skipped);
        check(ok && skipped == 0 && out.size() == 2, "a repeated id leaves one record and no skip");
        check(out.size() == 2 && std::strcmp(out[0].reason, "second") == 0, "the later record wins");
        check(problems.size() == 1 && problems[0] == "record 2 repeats an id", "and the repeat is said");
    }

    // 5. A text that is not a list is refused whole.
    {
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = 0;
        check(!ParseBans("[]", &out, &problems, &skipped), "a non-object root is refused");
        check(!ParseBans("{\"bans\": 3}", &out, &problems, &skipped), "an object without a bans array is refused");
        check(!ParseBans("{\"bans\": [", &out, &problems, &skipped), "a truncated text is refused");
        check(!ParseBans("", &out, &problems, &skipped), "an empty text is refused");
    }

    // 6. A field longer than its buffer is cut on a character boundary.
    {
        std::string name;
        for (int i = 0; i < 30; ++i) name += "\xE3\x81\x82";  // 90 bytes of three-byte codepoints
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = -1;
        const bool ok = ParseBans(Doc({Rec(kIdA, ", \"name\": \"" + name + "\"")}), &out, &problems, &skipped);
        check(ok && out.size() == 1 && std::strlen(out[0].nick) == 78,
              "90 bytes of nick are cut to 78, a whole number of codepoints, under the 80-byte cap");
    }

    // 7. Text that is not UTF-8 serializes (the invalid byte is replaced) and parses back.
    {
        std::vector<Entry> in = {Make(kIdA, "n", "", "bad\xFF" "tail", 1)};
        const std::string text = SerializeBans(in);
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = -1;
        check(!text.empty() && ParseBans(text, &out, &problems, &skipped) && skipped == 0 && out.size() == 1,
              "invalid UTF-8 in a reason still serializes to a readable file");
    }

    // 8. The address rule.
    check(!IsBannableAddress("") && !IsBannableAddress("::") && !IsBannableAddress("0.0.0.0"),
          "an empty or unspecified address is not bannable");
    check(!IsBannableAddress("127.0.0.1") && !IsBannableAddress("::1"), "loopback is not bannable");
    check(IsBannableAddress("10.0.0.5"), "a private address is bannable");

    // 9. The address index, over the pure functions only.
    {
        const std::vector<Entry> set = {
            Make(kIdA, "a", "10.0.0.5", "", 1),
            Make(kIdB, "b", "", "", 2),
            Make(kIdC, "c", "::", "", 3),
            Make(kIdD, "d", "127.0.0.1", "", 4),
        };
        const AddressIndex idx = BuildAddressIndex(set);
        const std::string* a = LookupAddress(idx, "10.0.0.5");
        check(a && *a == kIdA, "a bannable address finds its entry");
        check(LookupAddress(idx, "") == nullptr && LookupAddress(idx, "::") == nullptr,
              "an empty or unspecified address finds nothing");
        check(LookupAddress(idx, "10.0.0.6") == nullptr, "another address finds nothing");
        check(LookupAddress(idx, "127.0.0.1") == nullptr && idx.size() == 1, "a loopback entry is not indexed");
    }

    // 10. What the question before a ban says about an address (moderation::AddressState).
    {
        using coop::moderation::AddressState;
        using coop::moderation::AddressStateFor;
        check(AddressStateFor("10.0.0.5") == AddressState::Known, "an address a ban can name is Known");
        check(AddressStateFor("") == AddressState::None && AddressStateFor("::") == AddressState::None &&
                  AddressStateFor("127.0.0.1") == AddressState::None,
              "no address, an unspecified one and loopback are None");
    }

    // 11. A reason is cut to its byte cap on a code point: 60 Cyrillic letters are 120 bytes, and 47 of them fit.
    {
        std::string long_;
        for (int i = 0; i < 60; ++i) long_ += "\xD0\xB1";
        const std::string cut = CutReason(long_);
        check(cut.size() == 94 && long_.compare(0, cut.size(), cut) == 0, "a Cyrillic reason is cut to 47 whole letters");
        check(CutReason(std::string(120, 'a')).size() == kReasonMaxBytes && CutReason("short") == "short",
              "an ASCII reason is cut to the cap and a short one is left alone");
    }

    // 12. The makers: a guest neither lifts, replaces nor shortens the host's ban; it does another guest's; the
    // host does all.
    {
        std::vector<Entry> set = {Make(kIdA, "a", "10.0.0.5", "host", 1)};
        check(LiftBan(set, kIdA, kGuestA) == RecordWrite::HostsRecord && set.size() == 1,
              "a guest does not lift the host's ban");
        check(PutBan(set, Make(kIdA, "a", "", "guest", 2, kGuestA)) == RecordWrite::HostsRecord &&
                  set.size() == 1 && std::strcmp(set[0].reason, "host") == 0 &&
                  std::strcmp(set[0].address, "10.0.0.5") == 0 && set[0].by[0] == '\0',
              "a guest does not replace it, and its address stays");
        check(LiftBan(set, kIdB, kGuestA) == RecordWrite::Nothing && LiftBan(set, kIdA, "") == RecordWrite::Done &&
                  set.empty(),
              "an id with no record is nothing to lift, and the host lifts its own");
        check(PutBan(set, Make(kIdB, "b", "", "a", 3, kGuestA)) == RecordWrite::Done &&
                  PutBan(set, Make(kIdB, "b", "", "b", 4, kGuestB)) == RecordWrite::Done && set.size() == 1 &&
                  LiftBan(set, kIdB, kGuestA) == RecordWrite::Done,
              "a guest replaces and lifts another guest's ban");
        PutBan(set, Make(kIdC, "c", "", "guest", 5, kGuestA));
        check(PutBan(set, Make(kIdC, "c", "", "host", 6)) == RecordWrite::Done &&
                  LiftBan(set, kIdC, kGuestA) == RecordWrite::HostsRecord && LiftBan(set, kIdC, "") == RecordWrite::Done,
              "the host replaces a guest's ban, which is then the host's");
    }

    // 13. The maker field: whatever it lacks or holds wrong reads as the host's and keeps its record.
    {
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = -1;
        const bool ok = ParseBans(
            Doc({Rec(kIdA, ""), Rec(kIdB, ", \"by\": [1]"), Rec(kIdC, ", \"by\": \"x\""),
                 Rec(kIdD, ", \"by\": \"1111111111111111111111111111111A\"")}),
            &out, &problems, &skipped);
        check(ok && skipped == 0 && out.size() == 4 && out[0].by[0] == '\0' && out[1].by[0] == '\0' &&
                  out[2].by[0] == '\0' && std::strcmp(out[3].by, kGuestA) == 0,
              "a maker that is absent, of a wrong type or no id is the host's; an upper-case id is lowered");
    }

    // 14. A guest's ban holds the id alone.
    check(coop::moderation::KeepsAddress("") && !coop::moderation::KeepsAddress(kGuestA),
          "the host's ban holds the address and a guest's does not");

    if (pass == total) {
        UE_LOGI("ban_list selftest: ALL PASS (%d checks)", total);
        return true;
    }
    return false;
}

}  // namespace coop::ban_list
