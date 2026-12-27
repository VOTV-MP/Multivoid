// coop/content_policy/server_memory.cpp -- see coop/content_policy/server_memory.h.

#include "coop/content_policy/server_memory.h"

#include "server_memory_table.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/mod_data/data_place.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/hot_path_guard.h"   // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/log.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace coop::content_policy::server_memory {

static constexpr size_t kKeyChars = 68;  // "gen:" + 64 hex
// What the reader takes of the file at most: every line at its cap and its newline, and a header. A longer file is a
// forged or a damaged one, and the rest of it is not read.
static constexpr size_t kMaxFileBytes = kMaxLines * (kMaxLineBytes + 2) + 4096;
static std::vector<Row> g_rows;   // game thread only
static bool             g_noFolderNoted = false;

static bool IsLowerHex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

static bool IsDate(std::string_view d) {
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
static bool ParseAnswers(std::string_view field, Answer (&out)[kKindCount]) {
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

// Whether any kind has an answer: a line with none would say nothing.
bool AnyAnswered(const Answer (&answers)[kKindCount]) {
    for (const Answer a : answers)
        if (a != Answer::Unasked) return true;
    return false;
}

// One line to a row, or the rule it broke.
static const char* ParseLine(std::string_view line, Row& row) {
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

static fs::path FilePath() {
    const std::wstring& dir = coop::data_place::PersonalDir();
    if (dir.empty()) return {};
    return fs::path(dir) / L"content_servers.txt";
}

static std::string Today() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &now);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    return buf;
}

static void NoFolder() {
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

// The whole file from `rows`. Cached rather than flushed: it is a click's write on the game thread, and a kill
// before the cache drains costs one more question, never a cut file (the move is one step).
static bool WriteFile(const fs::path& path, const std::vector<Row>& rows) {
    const atomic_file::Result r = atomic_file::Write(path, Serialize(rows), atomic_file::Mode::Replace,
                                                     atomic_file::Sync::Cached);
    if (!r.ok())
        UE_LOGW("content_policy: could not write '%ls' (%s) -- the answer holds for this run only", path.c_str(),
                atomic_file::Describe(r).c_str());
    return r.ok();
}

// One server's new answers, into the file at `path` and into `table`, this run's. The file is read again first
// and only this server's line changes in it, so a yes another game has taken back stays taken back. No path or a
// file that cannot be read is not written: the answers hold in `table` alone, and the return is false when they
// changed it or were confirmed.
bool StoreAt(const fs::path& path, std::vector<Row>& table, const std::string& hostKey, const std::string& nick,
             const Answer (&answers)[kKindCount], bool confirmed, const std::string& date) {
    std::vector<Row> rows;
    const bool read = !path.empty() && ReadTable(path, rows);
    if (!read) {
        rows = table;
        if (!path.empty())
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
    if (!ReadTable(path, g_rows)) {
        UE_LOGW("content_policy: no server is remembered this run");
        return;
    }
    UE_LOGI("content_policy: %zu remembered server(s)", Count());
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
    return StoreAt(path, g_rows, hostKey, CleanNick(nick), answers, confirmed, Today());
}

bool ForgetAll() {
    UE_ASSERT_GAME_THREAD("server_memory::ForgetAll");
    g_rows.clear();
    const fs::path path = FilePath();
    if (path.empty()) NoFolder();
    return !path.empty() && WriteFile(path, g_rows);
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
    const bool written = !path.empty() && WriteFile(path, g_rows);
    return written && rep.skipped == 0;
}

}  // namespace coop::content_policy::server_memory
