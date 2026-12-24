// coop/content_policy/server_memory.cpp -- see coop/content_policy/server_memory.h.

#include "coop/content_policy/server_memory.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/player_data/data_home.h"
#include "coop/player_data/scratch_tree.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/hot_path_guard.h"   // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace coop::content_policy::server_memory {
namespace {

constexpr size_t kKeyChars = 68;  // "gen:" + 64 hex
// What the reader takes of the file at most: every line at its cap and its newline, and a header. A longer file is a
// forged or a damaged one, and the rest of it is not read.
constexpr size_t kMaxFileBytes = kMaxLines * (kMaxLineBytes + 2) + 4096;
struct Row {
    std::string key;
    Answer      answers[kKindCount] = {};
    std::string nick;
    std::string date;
};

struct Report {
    size_t      skipped = 0;
    size_t      firstLine = 0;
    const char* firstWhy = nullptr;
    void Note(size_t line, const char* why) {
        if (skipped++ == 0) { firstLine = line; firstWhy = why; }
    }
};

std::vector<Row> g_rows;   // game thread only
bool             g_noFolderNoted = false;

bool IsLowerHex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

bool IsDate(std::string_view d) {
    if (d.size() != 10 || d[4] != '-' || d[7] != '-') return false;
    for (size_t i = 0; i < d.size(); ++i)
        if (i != 4 && i != 7 && (d[i] < '0' || d[i] > '9')) return false;
    const int year = std::atoi(std::string(d.substr(0, 4)).c_str());
    const int month = std::atoi(std::string(d.substr(5, 2)).c_str());
    const int day = std::atoi(std::string(d.substr(8, 2)).c_str());
    return year >= 2000 && month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

// A nick as it may stand in the file: well-formed UTF-8, at most kMaxNickChars codepoints, no byte of a control
// character or of the separator, and nothing the display filter would remove. The nick is drawn, so the file's copy
// holds the same bar as a host's own.
bool IsCleanNick(const std::string& nick) {
    for (const unsigned char c : nick)
        if (c < 0x20 || c == 0x7f || c == '|') return false;
    std::wstring w;
    if (!coop::text::FromUtf8Strict(nick.data(), nick.size(), &w)) return false;
    return coop::text::CountCodepoints(w) <= kMaxNickChars && coop::text::FilterNameChars(w) == w;
}

// What a host's nick becomes on its way to the file: the separator, CR, LF and every control character replaced by
// `_`, then the display filter and the cap. Input that is not UTF-8 is an empty nick.
std::string CleanNick(const std::string& raw) {
    std::string s = raw;
    for (char& ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7f || c == '|') ch = '_';
    }
    std::wstring w;
    if (!coop::text::FromUtf8Strict(s.data(), s.size(), &w)) return {};
    w = coop::text::CapCodepoints(coop::text::FilterNameChars(w), kMaxNickChars);
    return coop::text::ToUtf8Exact(w);
}

int FindKind(std::string_view token) {
    for (size_t i = 0; i < kKindCount; ++i)
        if (token == kKindTokens[i]) return static_cast<int>(i);
    return -1;
}

// The answers field: `<kind>=<yes|no>` joined by `,`; every kind at most once, at least one pair.
bool ParseAnswers(std::string_view field, Answer (&out)[kKindCount]) {
    bool any = false;
    while (!field.empty()) {
        const size_t comma = field.find(',');
        const std::string_view pair = field.substr(0, comma);
        field = comma == std::string_view::npos ? std::string_view{} : field.substr(comma + 1);
        const size_t eq = pair.find('=');
        if (eq == std::string_view::npos) return false;
        const int kind = FindKind(pair.substr(0, eq));
        const std::string_view value = pair.substr(eq + 1);
        if (kind < 0 || out[kind] != Answer::Unasked) return false;
        if (value == "yes") out[kind] = Answer::Yes;
        else if (value == "no") out[kind] = Answer::No;
        else return false;
        any = true;
    }
    return any;
}

constexpr const char* kWhyTooLong = "longer than a line may be";

// Whether any kind has an answer: a line with none would say nothing.
bool AnyAnswered(const Answer (&answers)[kKindCount]) {
    for (const Answer a : answers)
        if (a != Answer::Unasked) return true;
    return false;
}

// One line to a row, or the rule it broke.
const char* ParseLine(std::string_view line, Row& row) {
    if (line.size() > kMaxLineBytes) return kWhyTooLong;
    std::string_view f[4];
    size_t from = 0;
    for (int i = 0; i < 4; ++i) {
        const size_t bar = line.find('|', from);
        if (i < 3) {
            if (bar == std::string_view::npos) return "fewer than four fields";
            f[i] = line.substr(from, bar - from);
            from = bar + 1;
        } else {
            if (bar != std::string_view::npos) return "more than four fields";
            f[i] = line.substr(from);
        }
    }
    row.key.assign(f[0]);
    if (!IsHostKey(row.key)) return "not a host key";
    if (!ParseAnswers(f[1], row.answers)) return "the answers are not kind=yes|no, each kind once";
    row.nick.assign(f[2]);
    if (!IsCleanNick(row.nick)) return "the nick is not a clean one";
    if (!IsDate(f[3])) return "the date is not yyyy-mm-dd";
    row.date.assign(f[3]);
    return nullptr;
}

// The file's text to rows: a comment or an empty line is neither a row nor a fault; a repeated key and a line past
// kMaxLines are skipped like a broken one.
std::vector<Row> Parse(std::string_view text, Report& rep) {
    std::vector<Row> rows;
    size_t lineNo = 0;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty() || line[0] == '#') continue;
        Row row;
        const char* why = ParseLine(line, row);
        if (!why && rows.size() >= kMaxLines) why = "past the last line the file holds";
        if (!why)
            for (const Row& have : rows)
                if (have.key == row.key) { why = "a second line for one server"; break; }
        if (why) { rep.Note(lineNo, why); continue; }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string Serialize(const std::vector<Row>& rows) {
    std::string text =
        "# Multivoid: the servers whose custom content you answered for, one per line:\n"
        "# gen:<the host's key>|<kind>=yes|no,...|<its name>|<date>. Delete a line to be asked again.\n";
    for (const Row& r : rows) {
        text += r.key;
        text += '|';
        bool first = true;
        for (size_t i = 0; i < kKindCount; ++i) {
            if (r.answers[i] == Answer::Unasked) continue;
            if (!first) text += ',';
            first = false;
            text += kKindTokens[i];
            text += r.answers[i] == Answer::Yes ? "=yes" : "=no";
        }
        text += '|';
        text += r.nick;
        text += '|';
        text += r.date;
        text += '\n';
    }
    return text;
}

// This server's row takes `answers`, and goes when none is left. A confirmed write takes the nick and the date; past
// kMaxLines the oldest date goes, the row just written never. True when a row was added, dropped or changed its answers.
bool ApplyStore(std::vector<Row>& rows, const std::string& key, const std::string& nick,
                const Answer (&answers)[kKindCount], bool confirmed, const std::string& date) {
    size_t at = rows.size();
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].key == key) { at = i; break; }
    const bool have = at != rows.size();
    if (!AnyAnswered(answers)) {
        if (have) rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(at));
        return have;
    }
    if (!have) {
        rows.push_back(Row{});
        rows.back().key = key;
    }
    Row& r = rows[at];
    bool changed = !have;
    for (size_t i = 0; i < kKindCount; ++i) {
        changed = changed || r.answers[i] != answers[i];
        r.answers[i] = answers[i];
    }
    if (confirmed || !have) {
        r.nick = nick;
        r.date = date;
    }
    while (rows.size() > kMaxLines) {
        size_t oldest = rows.size();
        for (size_t i = 0; i < rows.size(); ++i) {
            if (i == at) continue;
            if (oldest == rows.size() || rows[i].date < rows[oldest].date) oldest = i;
        }
        rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(oldest));
        if (oldest < at) --at;
    }
    return changed;
}

const Row* Find(const std::vector<Row>& rows, const std::string& key) {
    for (const Row& r : rows)
        if (r.key == key) return &r;
    return nullptr;
}

fs::path FilePath() { return fs::path(coop::data_home::PathOf(coop::data_home::kContentServersUnit)); }

std::string Today() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &now);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    return buf;
}

void NoFolder() {
    if (g_noFolderNoted) return;
    g_noFolderNoted = true;
    UE_LOGW("content_policy: the mod has no data folder -- the servers you answer for are not kept past this run");
}

// The file's lines as they stand, into `rows`. False when there is a file and it cannot be read; no file is no lines.
bool ReadTable(const fs::path& path, std::vector<Row>& rows) {
    rows.clear();
    std::error_code ec;
    if (!fs::exists(path, ec)) return !ec;
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        UE_LOGW("content_policy: cannot open '%ls'", path.c_str());
        return false;
    }
    std::string text(kMaxFileBytes + 1, '\0');
    f.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (f.bad()) return false;
    text.resize(static_cast<size_t>(f.gcount()));
    const bool tooLong = text.size() > kMaxFileBytes;
    if (tooLong) text.resize(kMaxFileBytes);
    Report rep;
    rows = Parse(text, rep);
    if (tooLong) rep.Note(0, "the file is longer than it may be; the rest is not read");
    if (rep.skipped)
        UE_LOGW("content_policy: %zu line(s) of '%ls' skipped (the first, line %zu: %s)", rep.skipped, path.c_str(),
                rep.firstLine, rep.firstWhy);
    return true;
}

// Whether the file is an old copy, read because the data folder cannot be: it may hold a yes taken back since,
// so it gives no yes and is not written.
bool OldCopy() { return coop::data_home::Of(coop::data_home::kContentServersUnit).oldCopy; }

// Leaves the noes alone: a yes becomes unasked, and a line left with no answer goes.
void DropYes(std::vector<Row>& rows) {
    for (Row& r : rows)
        for (Answer& a : r.answers)
            if (a == Answer::Yes) a = Answer::Unasked;
    std::erase_if(rows, [](const Row& r) { return !AnyAnswered(r.answers); });
}

// The table as a run takes it from the file at `path`. False when there is a file and it cannot be read.
bool LoadTable(const fs::path& path, bool oldCopy, std::vector<Row>& rows) {
    if (!ReadTable(path, rows)) return false;
    if (oldCopy) DropYes(rows);
    return true;
}

// The whole file from `rows`. Cached rather than flushed: it is a click's write on the game thread, and a kill
// before the cache drains costs one more question, never a cut file (the move is one step).
bool WriteFile(const fs::path& path, const std::vector<Row>& rows) {
    const atomic_file::Result r = atomic_file::Write(path, Serialize(rows), atomic_file::Mode::Replace,
                                                     atomic_file::Sync::Cached);
    if (!r.ok())
        UE_LOGW("content_policy: could not write '%ls' (%s) -- the answer holds for this run only", path.c_str(),
                atomic_file::Describe(r).c_str());
    return r.ok();
}

// One server's new answers, into the file at `path` and into `table`, this run's. The file is read again first
// and only this server's line changes in it, so a yes another game has taken back stays taken back. An old copy,
// no path or a file that cannot be read is not written: the answers hold in `table` alone, and the return is
// false when they changed it or were confirmed.
bool StoreAt(const fs::path& path, bool oldCopy, std::vector<Row>& table, const std::string& hostKey,
             const std::string& nick, const Answer (&answers)[kKindCount], bool confirmed, const std::string& date) {
    std::vector<Row> rows;
    const bool read = !oldCopy && !path.empty() && ReadTable(path, rows);
    if (!read) {
        rows = table;
        if (!oldCopy && !path.empty())
            UE_LOGW("content_policy: '%ls' cannot be read, so it is not written -- the answer holds for this run only",
                    path.c_str());
    }
    const bool changed = ApplyStore(rows, hostKey, nick, answers, confirmed, date);
    if (!changed && !(confirmed && AnyAnswered(answers))) {   // no line of the file is touched
        table = std::move(rows);
        return true;
    }
    if (read && WriteFile(path, rows)) {
        table = std::move(rows);
        return true;
    }
    ApplyStore(table, hostKey, nick, answers, confirmed, date);   // the answer holds for this run
    return false;
}

}  // namespace

bool IsHostKey(const std::string& key) {
    if (key.size() != kKeyChars || key.compare(0, 4, "gen:") != 0) return false;
    for (size_t i = 4; i < key.size(); ++i)
        if (!IsLowerHex(key[i])) return false;
    return true;
}

void Load() {
    UE_ASSERT_GAME_THREAD("server_memory::Load");
    static const bool kSelftestOk = RunSelftest();
    (void)kSelftestOk;
    g_rows.clear();
    const fs::path path = FilePath();
    if (path.empty()) return;
    std::error_code ec;
    if (!fs::exists(path, ec)) return;
    if (!LoadTable(path, OldCopy(), g_rows)) {
        UE_LOGW("content_policy: no server is remembered this run");
        return;
    }
    UE_LOGI("content_policy: %zu remembered server(s)%s", Count(),
            OldCopy() ? " -- an old copy, so only the refusals are kept and nothing is written to it" : "");
}

Answer Remembered(const std::string& hostKey, Kind kind) {
    UE_ASSERT_GAME_THREAD("server_memory::Remembered");
    if (static_cast<size_t>(kind) >= kKindCount) return Answer::Unasked;
    const Row* r = Find(g_rows, hostKey);
    return r ? r->answers[static_cast<size_t>(kind)] : Answer::Unasked;
}

bool Store(const std::string& hostKey, const std::string& nick, const Answer (&answers)[kKindCount], bool confirmed) {
    UE_ASSERT_GAME_THREAD("server_memory::Store");
    if (!IsHostKey(hostKey)) return !confirmed;
    const fs::path path = FilePath();
    if (path.empty()) NoFolder();
    return StoreAt(path, OldCopy(), g_rows, hostKey, CleanNick(nick), answers, confirmed, Today());
}

bool ForgetAll() {
    UE_ASSERT_GAME_THREAD("server_memory::ForgetAll");
    g_rows.clear();
    const fs::path path = FilePath();
    if (path.empty()) NoFolder();
    return !path.empty() && !OldCopy() && WriteFile(path, g_rows);
}

size_t Count() { return g_rows.size(); }

std::string DevText() {
    UE_ASSERT_GAME_THREAD("server_memory::DevText");
    return Serialize(g_rows);
}

bool DevPutText(const std::string& text) {
    UE_ASSERT_GAME_THREAD("server_memory::DevPutText");
    Report rep;
    g_rows = Parse(text, rep);
    const fs::path path = FilePath();
    const bool written = !path.empty() && !OldCopy() && WriteFile(path, g_rows);
    return written && rep.skipped == 0;
}

// ---- the boot selftest ----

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

        // The read before a write, and an old copy, over a file in a scratch folder.
        const std::wstring dataDir = ue_wrap::paths::ModDataDir();
        if (!dataDir.empty()) {
            namespace scratch = coop::player_data::scratch;
            const fs::path folder = scratch::Make(dataDir, L"multivoid.selftest-memory.");
            const fs::path file = folder / L"content_servers.txt";
            const Answer yes[kKindCount] = {Answer::Yes}, no[kKindCount] = {Answer::No};
            // This run holds a yes that the file no longer does: another game has taken it back.
            std::vector<Row> held, theirs;
            ApplyStore(held, a, "", yes, true, d1);
            ApplyStore(theirs, b, "", yes, true, d1);
            scratch::Put(file, Serialize(theirs).c_str());
            const bool stored = StoreAt(file, false, held, b, "", no, true, d2);
            std::vector<Row> kept;
            check(stored && ReadTable(file, kept) && kept.size() == 1 && Find(kept, a) == nullptr &&
                      Find(held, a) == nullptr && kept[0].answers[0] == Answer::No,
                  "a yes taken back by another game is not written back");
            ApplyStore(theirs, a, "", no, true, d1);
            const std::string old = Serialize(theirs);
            scratch::Put(file, old.c_str());
            std::vector<Row> rows;
            check(LoadTable(file, true, rows) && rows.size() == 1 && Find(rows, a) != nullptr &&
                      rows[0].answers[0] == Answer::No,
                  "an old copy gives its refusals and no yes");
            const bool refused = !StoreAt(file, true, rows, b, "", yes, true, d2);
            std::ifstream in(file, std::ios::binary);
            const std::string after((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.close();
            check(refused && Find(rows, b) != nullptr && after == old,
                  "an old copy is not written, and a new answer holds for the run");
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
