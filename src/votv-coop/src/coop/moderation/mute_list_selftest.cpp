// coop/moderation/mute_list_selftest.cpp -- the un-gated selftest of mute_list's codec, its ends and its file,
// run once per process. The live store is never touched: every case runs on a Store of its own, the file cases
// over a scratch folder in the mod's data folder. The times are pinned numbers, never a clock.

#include "coop/moderation/mute_list.h"

#include "coop/moderation/record_file.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

namespace coop::mute_list {
namespace {

namespace fs = std::filesystem;

constexpr const char* kIdA = "0123456789abcdef0123456789abcdef";
constexpr const char* kIdB = "fedcba9876543210fedcba9876543210";
constexpr const char* kIdC = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
// The makers: two guests. The host's mark is the empty maker.
constexpr const char* kGuestA = "1111111111111111111111111111111a";
constexpr const char* kGuestB = "2222222222222222222222222222222b";
using coop::moderation::RecordWrite;

std::string Rec(const char* id, const std::string& fields) {
    return std::string("{\"id\": \"") + id + "\"" + fields + "}";
}

std::string Doc(const std::vector<std::string>& recs) {
    std::string s = "{\"mutes\": [";
    for (size_t i = 0; i < recs.size(); ++i) s += (i ? ", " : "") + recs[i];
    return s + "]}";
}

void Put(const fs::path& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
}

bool Holds(const fs::path& path, const std::string& text) {
    const coop::record_file::WholeFile file = coop::record_file::ReadWhole(path);
    return file.state == coop::record_file::FileState::Text && file.text == text;
}

bool RunBody() {
    namespace L = ue_wrap::log;
    L::Capture held;   // the refusals and the unreadable files below say so on purpose
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        L::WriteUncaptured(L::Level::Error, "mute_list selftest FAIL: %s", what);
    };

    // 1. A missing field takes its default; a wrong one skips its record and no other.
    {
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = -1;
        bool ok = ParseMutes(Doc({Rec(kIdA, "")}), &out, &problems, &skipped);
        check(ok && skipped == 0 && out.size() == 1 && out[0].nick[0] == '\0' && out[0].reason[0] == '\0' &&
                  out[0].mutedUnix == 0 && out[0].untilUnix == 0,
              "a record with an id only loads, with no name, no reason and no end");
        ok = ParseMutes(Doc({Rec("not-hex", ""), Rec(kIdA, ", \"nick\": 4"), Rec(kIdB, ", \"until\": \"soon\""),
                             Rec(kIdC, ", \"until\": 9")}),
                        &out, &problems, &skipped);
        check(ok && skipped == 3 && out.size() == 1 && std::strcmp(out[0].id, kIdC) == 0 && out[0].untilUnix == 9,
              "a bad id, a numeric name and a worded end are skipped, and the record beside them loads");
        check(!ParseMutes("{\"gags\": []}", &out, &problems, &skipped) && !ParseMutes("[", &out, &problems, &skipped),
              "a text without a mutes array is refused whole");
    }

    // 2. The ends, on a store with no file.
    {
        Store store;
        check(!store.AnyMuted() && store.EarliestEnd() == 0, "a new store holds nobody and has no end");
        check(store.Add("abc", "x", "", 1, 0, "") == RecordWrite::Nothing && !store.AnyMuted(),
              "a malformed id is refused");
        check(store.Add(kIdA, "Ann", "spam", 100, 200, "") == RecordWrite::Done &&
                  store.Add(kIdB, "Bob", "", 110, 0, "") == RecordWrite::Done &&
                  store.Add(kIdC, "Cy", "", 120, 150, "") == RecordWrite::Done,
              "three players are muted");
        Entry e;
        check(store.Find(kIdA, 199, &e) && std::strcmp(e.reason, "spam") == 0 && e.untilUnix == 200,
              "a mute holds in the second before its end");
        check(!store.Find(kIdA, 200, &e), "and not in the second of its end");
        check(store.Find(kIdB, 4000000000LL, nullptr), "a mute with no end holds at any time");
        check(store.EarliestEnd() == 150, "the earliest end is the least of those that have one");
        check(store.DropEnded(149) == 0 && store.DropEnded(150) == 1 && store.List().size() == 2,
              "an ended record leaves at its end and not before");
        check(store.EarliestEnd() == 200, "and the earliest end follows");
        check(store.Add(kIdA, "Ann", "again", 130, 0, "") == RecordWrite::Done && store.List().size() == 2 &&
                  store.EarliestEnd() == 0 &&
                  store.Find(kIdA, 4000000000LL, &e) && std::strcmp(e.reason, "again") == 0,
              "a second mute of one id replaces the first");
        const std::vector<Entry> all = store.List();
        check(all.size() == 2 && all[0].mutedUnix == 130, "the list is newest first");
        check(store.Remove(kIdA, 0, "") == RecordWrite::Done && store.Remove(kIdA, 0, "") == RecordWrite::Nothing &&
                  store.Remove(kIdB, 0, "") == RecordWrite::Done && !store.AnyMuted(),
              "a lifted mute is gone, once");
    }

    // 2b. The makers: a guest neither lifts, replaces nor shortens the host's mute; it does another guest's; the
    // host does all.
    {
        Store store;
        Entry e;
        store.Add(kIdA, "Ann", "host", 100, 300, "");
        check(store.Remove(kIdA, 150, kGuestA) == RecordWrite::HostsRecord && store.Find(kIdA, 150, nullptr),
              "a guest does not lift the host's mute");
        check(store.Add(kIdA, "Ann", "guest", 150, 900, kGuestA) == RecordWrite::HostsRecord &&
                  store.Add(kIdA, "Ann", "guest", 150, 151, kGuestA) == RecordWrite::HostsRecord &&
                  store.Find(kIdA, 200, &e) && std::strcmp(e.reason, "host") == 0 && e.untilUnix == 300 &&
                  e.by[0] == '\0',
              "a guest neither replaces nor shortens it");
        check(store.Add(kIdA, "Ann", "after", 300, 0, kGuestA) == RecordWrite::Done && store.Find(kIdA, 1000, &e) &&
                  std::strcmp(e.by, kGuestA) == 0,
              "an ended mute of the host's is no record: a guest mutes anew, and the record is the guest's");
        check(store.Add(kIdA, "Ann", "b", 400, 500, kGuestB) == RecordWrite::Done &&
                  store.Remove(kIdA, 450, kGuestA) == RecordWrite::Done,
              "a guest replaces and lifts another guest's mute");
        store.Add(kIdA, "Ann", "a", 500, 0, kGuestA);
        check(store.Add(kIdA, "Ann", "host", 600, 0, "") == RecordWrite::Done && store.Find(kIdA, 700, &e) &&
                  e.by[0] == '\0' && store.Remove(kIdA, 700, kGuestA) == RecordWrite::HostsRecord &&
                  store.Remove(kIdA, 700, "") == RecordWrite::Done,
              "the host replaces and lifts a guest's mute, and what the host replaced is the host's");
        store.Add(kIdB, "Bob", "", 100, 200, "");
        check(store.Remove(kIdB, 200, kGuestA) == RecordWrite::Done, "an ended mute of the host's stands in no way");
    }

    // 2c. The maker field: whatever it lacks or holds wrong reads as the host's and keeps its record.
    {
        std::vector<Entry> out;
        std::vector<std::string> problems;
        int skipped = -1;
        const bool ok = ParseMutes(
            Doc({Rec(kIdA, ""), Rec(kIdB, ", \"by\": 7"), Rec(kIdC, ", \"by\": \"nobody\""),
                 Rec("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", ", \"by\": \"1111111111111111111111111111111A\"")}),
            &out, &problems, &skipped);
        check(ok && skipped == 0 && out.size() == 4 && out[0].by[0] == '\0' && out[1].by[0] == '\0' &&
                  out[2].by[0] == '\0' && std::strcmp(out[3].by, kGuestA) == 0,
              "a maker that is absent, of a wrong type or no id is the host's; an upper-case id is lowered");
    }

    // 3. The file: a second store reads what the first wrote, and a file it cannot read whole stays as it is.
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        L::WriteUncaptured(L::Level::Info, "mute_list selftest: disk cases skipped -- no data folder");
    } else {
        const fs::path scratch = fs::path(dataDir) / L"multivoid.selftest-mutes";
        const fs::path file = scratch / L"mutes.json";
        std::error_code ec;
        fs::remove_all(scratch, ec);
        fs::create_directories(scratch, ec);
        {
            Store writer;
            writer.Load(scratch.wstring());
            writer.Add(kIdA, "\xD0\x90\xD0\xBD\xD1\x8F", "spam", 100, 200, "");
            writer.Add(kIdB, "Bob", "", 110, 0, kGuestA);
            Store reader;
            reader.Load(scratch.wstring());
            Entry a, b;
            check(!reader.IsReadOnly() && reader.Find(kIdA, 150, &a) && reader.Find(kIdB, 150, &b) &&
                      std::strcmp(a.nick, "\xD0\x90\xD0\xBD\xD1\x8F") == 0 && std::strcmp(a.reason, "spam") == 0 &&
                      a.mutedUnix == 100 && a.untilUnix == 200 && b.untilUnix == 0 && reader.EarliestEnd() == 200 &&
                      a.by[0] == '\0' && std::strcmp(b.by, kGuestA) == 0,
                  "the mutes round-trip through the file");
        }
        {
            const std::string newer = Doc({Rec(kIdA, ", \"until\": {\"day\": 3}"), Rec(kIdB, "")});
            Put(file, newer);
            Store store;
            store.Load(scratch.wstring());
            check(store.IsReadOnly() && !store.Find(kIdA, 1, nullptr) && store.Find(kIdB, 1, nullptr),
                  "a record of a newer shape is skipped, the rest hold, and the store is read-only");
            check(store.Add(kIdC, "Cy", "", 1, 0, "") == RecordWrite::Done && store.Find(kIdC, 1, nullptr) &&
                      store.Remove(kIdB, 1, "") == RecordWrite::Done && Holds(file, newer),
                  "a read-only store mutes and lifts in memory and leaves the file as it was");
        }
        {
            const std::string foreign = "{\"version\": 2}";
            Put(file, foreign);
            Store store;
            store.Load(scratch.wstring());
            check(store.IsReadOnly() && !store.AnyMuted() && store.Add(kIdA, "", "", 1, 0, "") == RecordWrite::Done &&
                      Holds(file, foreign) &&
                      !store.Persisted(),
                  "an unreadable file holds nobody, is never rewritten, and what is changed is not kept");
        }
        {
            Store store;
            store.Load((scratch / L"gone").wstring());   // no such folder: the write has nowhere to go
            check(store.Persisted() && store.Add(kIdA, "Ann", "", 1, 0, "") == RecordWrite::Done &&
                      store.Find(kIdA, 1, nullptr) &&
                      !store.Persisted(),
                  "a write that fails leaves the mute in memory and says it is not kept");
            Put(file, Doc({}));
            store.Load(scratch.wstring());
            check(store.Persisted() && store.Add(kIdB, "Bob", "", 1, 0, "") == RecordWrite::Done && store.Persisted(),
                  "a write that succeeds is kept");
        }
        fs::remove_all(scratch, ec);
    }

    if (pass == total) {
        L::WriteUncaptured(L::Level::Info, "mute_list selftest: ALL PASS (%d checks)", total);
        return true;
    }
    return false;
}

}  // namespace

// Once per process: the file cases write a scratch folder, and a session Stop/Start would redo them; a later
// call returns the first run's verdict without output.
bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunBody(); });
    return verdict;
}

}  // namespace coop::mute_list
