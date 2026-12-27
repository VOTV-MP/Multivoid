// coop/content_policy/server_memory_selftest.cpp -- the boot selftest of the server memory: the pure parts over
// crafted lines, and the read before a write on a file in a scratch folder of the mod's folder.

#include "coop/content_policy/server_memory.h"

#include "server_memory_table.h"

#include "coop/atomic_file/scratch_tree.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace coop::content_policy::server_memory {

namespace {

std::string Key(char c) { return "gen:" + std::string(64, c); }

}  // namespace

bool RunSelftest() {
    static const bool kVerdict = [] {
        int pass = 0, total = 0;
        auto check = [&](bool ok, const char* what) {
            ++total;
            if (ok) { ++pass; return; }
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "server_memory selftest FAIL: %s", what);
        };
        const std::string a = Key('a'), b = Key('b');
        // Dates are built, never typed as literals, so no fixture reads as a diary entry.
        auto day = [](int y, int m, int d) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
            return std::string(buf);
        };
        const std::string d1 = day(2026, 12, 6), d2 = day(2026, 12, 7), d3 = day(2026, 12, 8);
        const std::string dOld = day(2026, 1, 1), dMid = day(2026, 6, 6);
        const std::string tail = "|n|" + d1;
        const std::string good = a + "|pictures=yes|Some Host|" + d1;

        // The grammar: one good line, then each rule on its own.
        {
            Report rep;
            const std::vector<Row> rows = Parse(good + "\n", rep);
            check(rows.size() == 1 && rep.skipped == 0 && rows[0].key == a && rows[0].answers[0] == Answer::Yes &&
                      rows[0].nick == "Some Host" && rows[0].date == d1,
                  "a good line is read whole");
        }
        struct Bad { const char* what; std::string line; };
        const Bad bads[] = {
            {"a key that is not gen:", "xyz:" + std::string(64, 'a') + "|pictures=yes" + tail},
            {"a key one digit short", "gen:" + std::string(63, 'a') + "|pictures=yes" + tail},
            {"a key in upper case", "gen:" + std::string(64, 'A') + "|pictures=yes" + tail},
            {"a key with a non-hex digit", "gen:" + std::string(63, 'a') + "g|pictures=yes" + tail},
            {"a kind this build does not know", a + "|sounds=yes" + tail},
            {"an answer that is neither yes nor no", a + "|pictures=maybe" + tail},
            {"a kind named twice", a + "|pictures=yes,pictures=no" + tail},
            {"an answer with no kind", a + "|=yes" + tail},
            {"no answers", a + "|" + tail},
            {"a nick with a tab", a + "|pictures=yes|a\tb|" + d1},
            {"a nick with a DEL", a + "|pictures=yes|a\x7f" "b|" + d1},
            {"a nick that is not UTF-8", a + "|pictures=yes|\xC3|" + d1},
            {"a nick of 33 characters", a + "|pictures=yes|" + std::string(33, 'n') + "|" + d1},
            {"a date that is not one", a + "|pictures=yes|n|" + day(2026, 13, 6)},
            {"a date in words", a + "|pictures=yes|n|yesterday"},
            {"three fields", a + "|pictures=yes|n"},
            {"five fields", a + "|pictures=yes" + tail + "|x"},
        };
        for (const Bad& bad : bads) {
            Report rep;
            check(Parse(bad.line + "\n", rep).empty() && rep.skipped == 1, bad.what);
        }
        {
            Answer none[kKindCount] = {}, some[kKindCount] = {};
            some[0] = Answer::No;
            check(!AnyAnswered(none) && AnyAnswered(some), "a line with every kind unasked has nothing to say");
        }
        {
            // A valid line cannot reach 512 bytes (a key, one kind, a 32-character nick and a date make about 220), so the cap
            // is shown by its own reason: a line made long by its nick and kinds is skipped as too long, before any field
            // is read, whatever the fields then hold.
            Report rep;
            const std::string longLine = a + "|pictures=yes,pictures=no|" + std::string(500, 'n') + "|" + d1;
            check(longLine.size() > kMaxLineBytes && Parse(longLine + "\n", rep).empty() && rep.skipped == 1 &&
                      std::strcmp(rep.firstWhy, kWhyTooLong) == 0,
                  "a line past 512 bytes is skipped for its length");
            Report ok;
            const std::string atCap = a + "|pictures=yes|" + std::string(kMaxLineBytes - (a.size() + 14 + 1 + d1.size()), 'n') + "|" + d1;
            check(atCap.size() == kMaxLineBytes && Parse(atCap + "\n", ok).empty() && ok.skipped == 1 &&
                      std::strcmp(ok.firstWhy, kWhyTooLong) != 0,
                  "a line of exactly 512 bytes is not skipped for its length");
        }
        {
            Report rep;
            const std::string text = "# a comment\n\n" + good + "\r\n" + b + "|pictures=no||" + day(2026, 1, 2) + "\n" +
                                     good + "\n";
            const std::vector<Row> rows = Parse(text, rep);
            check(rows.size() == 2 && rep.skipped == 1 && rep.firstLine == 5 &&
                      rows[1].answers[0] == Answer::No && rows[1].nick.empty(),
                  "a comment, an empty line, a CRLF and an empty nick pass; a second line for a server is the one skipped");
        }
        {
            std::string many;
            for (size_t i = 0; i < kMaxLines + 4; ++i) {
                char hex[17];
                std::snprintf(hex, sizeof(hex), "%016zx", i);
                std::string key = "gen:";
                for (int r = 0; r < 4; ++r) key += hex;
                many += key + "|pictures=yes||" + d1 + "\n";
            }
            Report rep;
            check(Parse(many, rep).size() == kMaxLines && rep.skipped == 4, "the file holds at most 256 lines");
        }

        // The round trip, a new answer in the one line, and whose nick and date it takes.
        {
            std::vector<Row> rows;
            const Answer yes[kKindCount] = {Answer::Yes}, no[kKindCount] = {Answer::No}, none[kKindCount] = {};
            ApplyStore(rows, a, "Some Host", yes, true, d1);
            Report rep;
            const std::vector<Row> back = Parse(Serialize(rows), rep);
            check(back.size() == 1 && rep.skipped == 0 && back[0].key == a && back[0].answers[0] == Answer::Yes &&
                      back[0].nick == "Some Host",
                  "what is written reads back");
            check(ApplyStore(rows, a, "Some Host", no, true, d2) && rows.size() == 1 && rows[0].answers[0] == Answer::No &&
                      rows[0].date == d2,
                  "a new answer for a kind replaces the old one, in the one line");
            check(!ApplyStore(rows, a, "Renamed", no, false, d3) && rows[0].nick == "Some Host" && rows[0].date == d2,
                  "the same answers, not confirmed, leave the line alone");
            check(!ApplyStore(rows, a, "Renamed", no, true, d3) && rows[0].nick == "Renamed" && rows[0].date == d3,
                  "confirmed, the line takes the nick and the date");
            check(Find(rows, b) == nullptr && Find(rows, a) != nullptr, "a server not in the table is not found");
            check(!ApplyStore(rows, b, "", none, false, d1) && rows.size() == 1, "nothing to keep adds no line");
            check(ApplyStore(rows, a, "", none, false, d1) && rows.empty(), "a line left with no answer goes");
        }

        // What answer_rule leaves to be kept after an answer without Remember (its own rows are the policy's): nothing of a
        // kept yes, whose empty line goes with it, and a kept no as it was.
        {
            const Answer yes[kKindCount] = {Answer::Yes}, no[kKindCount] = {Answer::No}, nothing[kKindCount] = {};
            std::vector<Row> rows;
            ApplyStore(rows, a, "", yes, true, d1);
            ApplyStore(rows, b, "", yes, true, d1);
            check(ApplyStore(rows, a, "", nothing, false, d2) && rows.size() == 1 && Find(rows, b) != nullptr,
                  "a kept yes taken back takes that server's line alone");
            check(ApplyStore(rows, b, "", nothing, false, d2) && rows.empty(), "the last one taken back leaves no line");
            ApplyStore(rows, a, "", no, true, d1);
            check(!ApplyStore(rows, a, "", no, false, d2) && rows.size() == 1 && rows[0].answers[0] == Answer::No,
                  "a kept no stays");
        }

        // The oldest date goes past the cap, and never the row just written.
        {
            std::vector<Row> rows;
            const Answer yes[kKindCount] = {Answer::Yes};
            for (size_t i = 0; i < kMaxLines; ++i) {
                Row r;
                char hex[17];
                std::snprintf(hex, sizeof(hex), "%016zx", i);
                r.key = "gen:";
                for (int k = 0; k < 4; ++k) r.key += hex;
                r.answers[0] = Answer::Yes;
                r.date = i == 7 ? dOld : dMid;
                rows.push_back(r);
            }
            const std::string oldest = rows[7].key;
            ApplyStore(rows, b, "", yes, true, d1);
            check(rows.size() == kMaxLines && Find(rows, oldest) == nullptr && Find(rows, b) != nullptr,
                  "past 256 servers the oldest date is dropped and the new one kept");
        }

        // The read before a write, over a file in a scratch folder.
        const std::wstring dataDir = ue_wrap::paths::ModDataDir();
        if (!dataDir.empty()) {
            namespace scratch = coop::atomic_file::scratch;
            const fs::path folder = scratch::Make(dataDir, L"multivoid.selftest-memory.");
            const fs::path file = folder / L"content_servers.txt";
            const Answer yes[kKindCount] = {Answer::Yes}, no[kKindCount] = {Answer::No};
            // This run holds a yes that the file no longer does: another game has taken it back.
            std::vector<Row> held, theirs;
            ApplyStore(held, a, "", yes, true, d1);
            ApplyStore(theirs, b, "", yes, true, d1);
            scratch::Put(file, Serialize(theirs).c_str());
            const bool stored = StoreAt(file, held, b, "", no, true, d2);
            std::vector<Row> kept;
            check(stored && ReadTable(file, kept) && kept.size() == 1 && Find(kept, a) == nullptr &&
                      Find(held, a) == nullptr && kept[0].answers[0] == Answer::No,
                  "a yes taken back by another game is not written back");
            std::error_code ec;
            fs::remove_all(folder, ec);
        }

        // The nick: the separator, the line breaks and every control character become `_`; `%` and `##` stay (the
        // dialog draws plain text); the cap is in characters.
        check(CleanNick("a|b\r\nc\x01" "d") == "a_b__c_d", "a nick's separator, line breaks and controls are replaced");
        check(CleanNick("100%##x") == "100%##x", "a % and a ## in a nick are kept: they are drawn as plain text");
        check(CleanNick(std::string(40, 'n')) == std::string(kMaxNickChars, 'n'), "a nick is capped at 32 characters");
        check(CleanNick("\xFF\xFE").empty(), "a nick that is not UTF-8 is empty");
        check(IsCleanNick(CleanNick("x|y\n" + std::string(50, 'z'))), "what the cleaner gives, the reader accepts");
        check(IsHostKey(a) && !IsHostKey("") && !IsHostKey(a + "0"), "the host key's shape");
        check(FindKind("pictures") == 0 && FindKind("models") == 1 && FindKind("sounds") == -1 &&
                  kKindTokens[kKindCount - 1] != nullptr,
              "every kind has a token");
        {
            Report rep;
            const std::vector<Row> rows = Parse(a + "|models=yes,pictures=no" + tail + "\n", rep);
            check(rows.size() == 1 && rep.skipped == 0 && rows[0].answers[0] == Answer::No &&
                      rows[0].answers[1] == Answer::Yes,
                  "each kind's answer is read by its token");
        }

        if (pass == total)
            UE_LOGI("server_memory selftest: ALL PASS (%d checks)", total);
        else
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "server_memory selftest: %d/%d checks passed", pass,
                                          total);
        return pass == total;
    }();
    return kVerdict;
}

}  // namespace coop::content_policy::server_memory
