// coop/comms/chat_channels_file_selftest.cpp -- the selftest of the channel table's file
// (coop/comms/chat_channels_file.h): the round trip, and the files that are refused and stay byte for byte. It writes
// under a scratch folder of its own in the mod's data folder, never a server's.
//
// Red arm: the dev row selftest_break_chat_channels makes the table check answer yes, so a file with a bad row loads.

#include "coop/comms/chat_channels_file.h"

#include "coop/moderation/record_file.h"
#include "coop/atomic_file/scratch_tree.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <mutex>
#include <string>

namespace coop::chat_channels_file {
namespace {

namespace fs = std::filesystem;
namespace Scratch = coop::atomic_file::scratch;
using coop::chat_channels::Channel;
using coop::chat_channels::Preset;
using coop::chat_channels::Table;
using coop::chat_channels::Word;

constexpr const wchar_t* kScratchPrefix = L"multivoid.selftest-chat.";

// A table that uses every field: the main channel nearby, a named one with a sign, a word with a tab.
Table Mine() {
    Table t;
    t.rows.push_back({0, Word::Nearby, {}, 15, 0, false, true});
    t.rows.push_back({0, Word::None, "\u0424\u0435\u0440\u043C\u0430 \"1\"", 0, '!', false, true});
    t.rows.push_back({0, Word::OutOfCharacter, {}, 0, 0, true, false});
    return t;
}

bool Same(const Table& a, const Table& b) {
    if (a.rows.size() != b.rows.size()) return false;
    for (size_t i = 0; i < a.rows.size(); ++i) {
        const Channel& x = a.rows[i];
        const Channel& y = b.rows[i];
        if (x.id != y.id || x.word != y.word || x.name != y.name || x.metres != y.metres || x.sign != y.sign ||
            x.tab != y.tab || x.overhead != y.overhead)
            return false;
    }
    return true;
}

bool Same(const Stored& a, const Stored& b) {
    if (a.preset != b.preset || a.own.has_value() != b.own.has_value()) return false;
    return !a.own || Same(*a.own, *b.own);
}

bool RunSelftestBody() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-file selftest FAIL: %s", what);
    };

    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGI("chat-file selftest: skipped -- no data folder");
        return true;
    }
    const fs::path scratch = Scratch::Make(dataDir, kScratchPrefix);
    std::error_code ec;
    fs::create_directories(scratch, ec);
    const std::wstring dir = scratch.wstring();

    {
        const ReadResult r = Read(dir);
        check(r.outcome == Outcome::Missing && Same(r.stored, Stored{}), "no file is one channel for everyone");
    }
    check(Read(L"").outcome == Outcome::Missing && !Write(L"", Stored{}), "no server folder: no read and no write");

    const Stored trips[] = {
        {Preset::OneForEveryone, std::nullopt},
        {Preset::Own, Mine()},
        {Preset::RolePlay, Mine()},  // the own table stays when a preset is chosen
    };
    for (const Stored& s : trips) {
        const bool wrote = Write(dir, s);
        const ReadResult r = Read(dir);
        check(wrote && r.outcome == Outcome::Loaded && Same(r.stored, s), "what was written is read back");
    }

    // A file of these bytes is refused at `row`, gives one channel for everyone and stays as it was.
    auto refused = [&](const std::string& bytes, int row) {
        Scratch::Put(scratch / L"chat.json", bytes.c_str());
        const auto before = Scratch::Tree(scratch);
        const ReadResult r = Read(dir);
        return r.outcome == Outcome::Refused && r.row == row && Same(r.stored, Stored{}) &&
               Scratch::Tree(scratch) == before;
    };
    const std::string good = "{\"version\":1,\"preset\":\"everyone\"}";
    const std::string mainRow = "{\"word\":\"everyone\",\"hears\":\"all\",\"tab\":false,\"overhead\":true}";
    // The own table of a file whose third row is `third`.
    auto third = [&](const std::string& rec) {
        return "{\"version\":1,\"preset\":\"own\",\"own\":[" + mainRow +
               ",{\"name\":\"a\",\"hears\":\"all\",\"tab\":true,\"overhead\":true}," + rec + "]}";
    };

    check(refused("{\"version\":1,", 0), "a broken file is refused and kept");
    check(refused("[]", 0), "a file that is no object is refused");
    check(refused("{\"version\":2,\"preset\":\"everyone\"}", 0), "a newer version is refused and kept");
    check(refused("{\"preset\":\"everyone\"}", 0), "a file with no version is refused");
    check(refused("{\"version\":1,\"preset\":\"shout\"}", 0), "an unknown preset is refused");
    check(refused("{\"version\":1,\"preset\":\"own\"}", 0), "the own preset without a table is refused");
    check(refused("{\"version\":1,\"preset\":\"everyone\",\"own\":[]}", 0), "an own table of no rows is refused");
    check(refused(third("{\"name\":\"b\",\"hears\":\"all\",\"tab\":false,\"overhead\":true}"), 3),
          "a row the check refuses is named");
    check(refused(third("{\"name\":\"b\",\"hears\":0,\"tab\":true,\"overhead\":true}"), 3), "0 metres are refused");
    check(refused(third("{\"name\":\"b\",\"hears\":65551,\"tab\":true,\"overhead\":true}"), 3),
          "a number past the field's range is refused, not cut");
    check(refused(third("{\"name\":\"b\",\"hears\":15.5,\"tab\":true,\"overhead\":true}"), 3),
          "a part of a metre is refused");
    check(refused(third("{\"word\":\"nearby\",\"name\":\"\",\"hears\":15,\"tab\":true,\"overhead\":true}"), 3),
          "a word beside a name is refused");
    check(refused(third("{\"word\":\"shout\",\"hears\":15,\"tab\":true,\"overhead\":true}"), 3),
          "an unknown word is refused");
    check(refused(third("{\"name\":\"b\",\"hears\":\"all\",\"sign\":\"!!\",\"tab\":true,\"overhead\":true}"), 3),
          "a sign of two characters is refused");
    check(refused(third("{\"name\":\"b\",\"hears\":\"all\",\"tab\":1,\"overhead\":true}"), 3),
          "a number where true or false belongs is refused");
    check(refused(third("7"), 3), "a row that is no object is refused");

    {
        const std::string atCap = good + std::string(static_cast<size_t>(kMaxBytes) - good.size(), ' ');
        Scratch::Put(scratch / L"chat.json", atCap.c_str());
        check(Read(dir).outcome == Outcome::Loaded, "a file of 64 KiB is read");
        check(refused(atCap + " ", 0), "a file over 64 KiB is refused and kept");
    }

    {
        const std::string bad = "{\"version\":1,";
        const fs::path kept = scratch / L"chat.json.refused";
        Scratch::Put(scratch / L"chat.json", bad.c_str());
        KeepRefused(dir);
        check(Write(dir, Stored{}) && coop::record_file::ReadWhole(kept).text == bad,
              "a refused file is kept before it is written over");
        KeepRefused(dir);
        check(coop::record_file::ReadWhole(kept).text == bad, "a file that reads is not kept in its place");
    }

    fs::remove_all(scratch, ec);

    if (pass == total) {
        UE_LOGI("chat-file selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-file selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace

// Once per process: it writes to disk, and a session Stop/Start would redo it; a later call returns the first verdict.
bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunSelftestBody(); });
    return verdict;
}

}  // namespace coop::chat_channels_file
