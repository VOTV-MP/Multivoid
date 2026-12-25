// coop/player_data/adoption.cpp -- see coop/player_data/adoption.h.

#include "coop/player_data/adoption.h"

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace coop::data_home {
namespace {

namespace fs = std::filesystem;

constexpr const wchar_t* kMarkFile = L"adopted.txt";
constexpr const wchar_t* kAdopting = L".adopting-";
constexpr const wchar_t* kReplaced = L".replaced-";

// The mark's state words: what became of the old bytes that were met. A word that is none of these is kept
// as it is, and there is nothing to do about its unit.
constexpr const char* kCopied = "copied";    // a server folder that stands in the data folder as a copy, not yet named
constexpr const char* kDiffers = "differs";  // the data folder had other bytes, and the player is not told yet
constexpr const char* kDone = "done";        // nothing more to say about these bytes
constexpr const char* kGone = "gone";        // met before and then not in the data folder: the question is open
constexpr const char* kTake = "take";        // answered "take them": carried out at the next start
constexpr const char* kFresh = "fresh";      // answered "start fresh": never asked again

// One line of the mark: <unit> TAB <data folder> TAB <digest> TAB <state>, in UTF-8.
struct Mark {
    std::string unit, folder, digest, state;
};

struct Marks {
    fs::path file;  // "" when there is no mod folder
    std::vector<Mark> rows;
    bool readable = true;  // a mark that is there and cannot be read is never written over
    bool failed = false;   // a write was refused and said
};

std::string Utf8(const std::wstring& w) {
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Wide(const std::string& s) {
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

bool SameName(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() && ::_wcsnicmp(a.data(), b.data(), a.size()) == 0;
}

bool Listed(const std::vector<std::wstring>& list, std::wstring_view unit) {
    return std::any_of(list.begin(), list.end(), [unit](const std::wstring& u) { return SameName(u, unit); });
}

bool Slurp(const fs::path& file, std::string& out) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

// A unit as a log line prints it: a server folder's id is made from the host's nick, so it carries the mark the
// bug report's redactor finds it by. The folders logged beside it need none: the redactor knows the account's
// own (coop/bug_report/report_redact.cpp).
std::string Logged(const std::wstring& unit) {
    const std::wstring all = ServerUnit({});
    if (unit.size() <= all.size() || !SameName(std::wstring_view(unit).substr(0, all.size()), all)) return Utf8(unit);
    return Utf8(all) + ue_wrap::log::Text(std::wstring_view(unit).substr(all.size()));
}

// What stands at a unit's path: nothing, the unit (a file, or a server's folder), or something else.
enum class Kind { Absent, Right, Wrong };

Kind KindOf(const fs::path& path, bool tree) {
    std::error_code ec;
    const fs::file_type type = fs::status(path, ec).type();
    if (type == fs::file_type::not_found) return Kind::Absent;
    return type == (tree ? fs::file_type::directory : fs::file_type::regular) ? Kind::Right : Kind::Wrong;
}

// The files under `root`, each with its path from there, sorted by it. False when the tree cannot be read.
bool FilesUnder(const fs::path& root, std::vector<std::pair<std::wstring, fs::path>>& out) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        const bool regular = it->is_regular_file(entry);
        if (entry) return false;
        if (regular) out.emplace_back(it->path().lexically_relative(root).generic_wstring(), it->path());
    }
    std::sort(out.begin(), out.end());
    return !ec;
}

// The unit's bytes hashed, as lower-case hex: a file's content, or a folder's files each with its name and
// length before it, the folder's own seal left out.
bool Digest(const fs::path& unit, bool tree, HashFn hash, std::string& out) {
    std::string all;
    if (!tree) {
        if (!Slurp(unit, all)) return false;
    } else {
        std::vector<std::pair<std::wstring, fs::path>> files;
        if (!FilesUnder(unit, files)) return false;
        for (const auto& [name, path] : files) {
            if (SameName(name, home_seal::kFile)) continue;
            std::string bytes;
            if (!Slurp(path, bytes)) return false;
            all += Utf8(name) + '\0' + std::to_string(bytes.size()) + '\0' + bytes;
        }
    }
    uint8_t digest[32];
    if (!hash(all.data(), all.size(), digest)) return false;
    static const char kHex[] = "0123456789abcdef";
    out.clear();
    for (const uint8_t b : digest) {
        out += kHex[b >> 4];
        out += kHex[b & 15];
    }
    return true;
}

bool WriteNew(const fs::path& file, const std::string& bytes) {
    return atomic_file::Write(file, bytes, atomic_file::Mode::CreateOnly, atomic_file::Sync::ToDisk).ok();
}

bool CopyUnit(const fs::path& from, const fs::path& to, bool tree) {
    std::string bytes;
    if (!tree) return Slurp(from, bytes) && WriteNew(to, bytes);
    std::error_code ec;
    if (!fs::create_directory(to, ec)) return false;
    for (fs::recursive_directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path relative = it->path().lexically_relative(from);
        const fs::path target = to / relative;
        std::error_code entry;
        if (it->is_directory(entry)) {
            fs::create_directories(target, entry);
        } else if (it->is_regular_file(entry) && !SameName(relative.native(), home_seal::kFile)) {
            if (!Slurp(it->path(), bytes) || !WriteNew(target, bytes)) return false;
        }
        if (entry) return false;
    }
    return !ec;
}

void Step(const Seams& seams, char done, const fs::path& at) {
    if (seams.after) seams.after(done, at);
}

// The unit copied into `<nw>.adopting-<pid>`, compared with its source, a server folder then sealed, and
// renamed `nw`, which is never replaced: null, or why not. The source is left as it is, and a folder made for
// the copy goes again.
const char* CopyIn(const fs::path& old, const fs::path& nw, bool tree, const std::string& digest, HashFn hash,
                   const std::string& binding, const Seams& seams) {
    const fs::path temp = fs::path(nw.native() + kAdopting + std::to_wstring(::GetCurrentProcessId()));
    std::error_code ec;
    const bool madeParent = fs::create_directories(nw.parent_path(), ec);
    const char* why = nullptr;
    std::string copied;
    if (ec) why = "its folder cannot be made";
    else if (!CopyUnit(old, temp, tree)) why = "it cannot be copied";
    else if (!Digest(temp, tree, hash, copied) || copied != digest) why = "the copy differs from its source";
    else if (tree && !home_seal::Write(temp, binding)) why = "the copy cannot be sealed";
    if (!why) {
        Step(seams, 'a', temp);
        if (!atomic_file::Commit(temp, nw, atomic_file::Mode::CreateOnly).ok()) why = "the copy cannot take its name";
    }
    if (why) {
        fs::remove_all(temp, ec);  // ours: made above
        if (madeParent) fs::remove(nw.parent_path(), ec);  // only an empty one goes
        return why;
    }
    Step(seams, 'c', nw);
    return nullptr;
}

// What a game that is gone left of a copy half made: `<unit>.adopting-<pid>`, and the temporary of a file
// writing into it. Ours by that name, so it goes.
void SweepHalfCopies(const fs::path& folder) {
    std::vector<fs::path> gone;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = it->path().filename().wstring();
        const size_t mark = name.find(kAdopting);
        if (mark == std::wstring::npos || mark == 0) continue;
        const size_t digits = mark + std::wcslen(kAdopting);
        const size_t rest = name.find_first_not_of(L"0123456789", digits);
        if (digits >= name.size() || rest == digits || (rest != std::wstring::npos && name[rest] != L'.')) continue;
        const unsigned long long pid = std::wcstoull(name.c_str() + digits, nullptr, 10);
        if (pid > 0xFFFFFFFFull) continue;
        const unsigned long id = static_cast<unsigned long>(pid);
        // One with our own id is from a process before us: nothing of ours is under way yet.
        if (id == ::GetCurrentProcessId() || !atomic_file::ProcessRunning(id)) gone.push_back(it->path());
    }
    for (const fs::path& p : gone) fs::remove_all(p, ec);
}

Marks ReadMarks(const std::wstring& modDir) {
    Marks marks;
    if (modDir.empty()) return marks;
    marks.file = fs::path(modDir) / kMarkFile;
    if (KindOf(marks.file, false) == Kind::Absent) return marks;
    std::string text;
    if (!Slurp(marks.file, text)) {
        marks.readable = false;
        return marks;
    }
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t a = line.find('\t');
        const size_t b = a == std::string::npos ? a : line.find('\t', a + 1);
        const size_t c = b == std::string::npos ? b : line.find('\t', b + 1);
        if (c == std::string::npos || a == 0) continue;
        marks.rows.push_back({line.substr(0, a), line.substr(a + 1, b - a - 1), line.substr(b + 1, c - b - 1),
                              line.substr(c + 1)});
    }
    return marks;
}

Mark* Find(Marks& marks, const std::string& unit, const std::string& folder) {
    for (Mark& m : marks.rows)
        if (::_stricmp(m.unit.c_str(), unit.c_str()) == 0 && ::_stricmp(m.folder.c_str(), folder.c_str()) == 0)
            return &m;
    return nullptr;
}

bool WriteMarks(Marks& marks, bool quiet) {
    if (marks.file.empty()) return false;
    atomic_file::Result r;
    if (marks.readable) {
        std::string text;
        for (const Mark& m : marks.rows) text += m.unit + '\t' + m.folder + '\t' + m.digest + '\t' + m.state + '\n';
        r = atomic_file::Write(marks.file, text, atomic_file::Mode::Replace, atomic_file::Sync::ToDisk);
        if (r.ok()) return true;
    }
    if (!marks.failed && !quiet)
        UE_LOGW("data_home: %ls cannot be %s -- what stands in the mod's folder is compared again at each start",
                marks.file.c_str(), marks.readable ? "written" : "read, so it is not written over");
    marks.failed = true;
    return false;
}

// The line of `unit` for this data folder, replaced or added, and written when it changed. False when it
// could not be written; the line stays in `marks`, so a later write of this start carries it.
bool Record(Marks& marks, const std::string& unit, const std::string& folder, const std::string& digest,
            const std::string& state, bool quiet) {
    Mark* m = Find(marks, unit, folder);
    if (m && m->digest == digest && m->state == state) return true;
    if (!m) m = &marks.rows.emplace_back();
    *m = {unit, folder, digest, state};
    return WriteMarks(marks, quiet);
}

// What a unit in this state has to be told or asked about.
void Pend(Table& table, const std::wstring& unit, bool tree, const std::string& digest, const std::string& state) {
    if (state == kDiffers) table.pending.differ.push_back(unit);
    else if (state == kCopied && tree) table.pending.copiedServers.push_back(unit);
    else if (state == kGone) {
        table.pending.gone.push_back(unit);
        table.goneDigest[unit] = digest;
    }
}

void UseOld(Table& table, const std::wstring& unit, const char* why, bool quiet) {
    table.pending.fromMod.push_back(unit);
    if (!quiet)
        UE_LOGW("data_home: %s is not taken into %ls (%s) -- it is used from the mod's folder this start",
                Logged(unit).c_str(), table.data.c_str(), why);
}

// `<path>.replaced-<UTC yyyymmdd-hhmmss>`, with `-<n>` while that name is taken.
fs::path AsideName(const fs::path& path) {
    SYSTEMTIME t{};
    ::GetSystemTime(&t);
    wchar_t stamp[32];
    std::swprintf(stamp, 32, L"%04u%02u%02u-%02u%02u%02u", static_cast<unsigned>(t.wYear),
                  static_cast<unsigned>(t.wMonth), static_cast<unsigned>(t.wDay), static_cast<unsigned>(t.wHour),
                  static_cast<unsigned>(t.wMinute), static_cast<unsigned>(t.wSecond));
    const std::wstring base = path.native() + kReplaced + stamp;
    fs::path aside = base;
    std::error_code ec;
    for (int n = 2; n < 100 && fs::exists(aside, ec); ++n) aside = base + L"-" + std::to_wstring(n);
    return aside;
}

// "Take them" carried out. The line turns to done before anything moves: an answer that cannot be marked so
// would be carried out again at every start, over what was made since, so then nothing moves. What stands at
// the unit's new place is renamed aside and the old one is copied as at the first meeting. A copy that fails
// puts the renamed one back and writes the answer again for a later start. A game that ends between these
// leaves the line done: with no unit at its place, the next start asks about it as gone.
void TakeOld(Table& table, Marks& marks, const std::wstring& unit, bool tree, const std::string& digest, HashFn hash,
             const Seams& seams, bool quiet) {
    const fs::path old = fs::path(table.mod) / unit;
    const fs::path nw = fs::path(table.data) / unit;
    const std::string name = Utf8(unit), folder = Utf8(table.data);
    if (!Record(marks, name, folder, digest, kDone, quiet)) {
        Find(marks, name, folder)->state = kTake;  // a later write of this start must not carry "done"
        if (!quiet)
            UE_LOGW("data_home: %s is not taken from the mod's folder: that cannot be marked first -- the next "
                    "start tries again", Logged(unit).c_str());
        return;
    }
    Step(seams, 'd', marks.file);
    const auto keepAnswer = [&] {
        if (!Record(marks, name, folder, digest, kTake, quiet) && !quiet)
            UE_LOGW("data_home: the answer to take %s could not be written again", Logged(unit).c_str());
    };
    fs::path aside;
    if (KindOf(nw, tree) != Kind::Absent) {
        aside = AsideName(nw);
        if (!atomic_file::Commit(nw, aside, atomic_file::Mode::CreateOnly).ok()) {
            keepAnswer();
            if (!quiet)
                UE_LOGW("data_home: %s in %ls cannot be renamed aside -- it stays in use, and the next start "
                        "tries again", Logged(unit).c_str(), table.data.c_str());
            return;
        }
        Step(seams, 'r', aside);
    }
    if (const char* why = CopyIn(old, nw, tree, digest, hash, table.binding, seams)) {
        const bool back = !aside.empty() && atomic_file::Commit(aside, nw, atomic_file::Mode::CreateOnly).ok();
        keepAnswer();
        if (back) {
            if (!quiet)
                UE_LOGW("data_home: %s is not taken from the mod's folder (%s) -- what stood in the data folder "
                        "is back in use, and the next start tries again", Logged(unit).c_str(), why);
        } else if (KindOf(nw, tree) != Kind::Right) {
            UseOld(table, unit, why, quiet);
        }
        return;
    }
    if (!quiet)
        UE_LOGI("data_home: %s taken from the mod's folder into %ls, as answered", Logged(unit).c_str(),
                table.data.c_str());
}

// One unit that the mod's folder holds. Old bytes this data folder has not met are copied when it has no such
// unit, else compared with what stands there. Met ones go by the state their line holds.
void TakeUnit(Table& table, Marks& marks, const std::wstring& unit, bool tree, HashFn hash, const Seams& seams,
              bool quiet) {
    const fs::path old = fs::path(table.mod) / unit;
    const fs::path nw = fs::path(table.data) / unit;
    const Kind was = KindOf(old, tree);
    if (was == Kind::Absent) return;
    const Kind there = KindOf(nw, tree);
    // With a mark that cannot be read nothing says what was met before, so what stands here is in force and is
    // neither compared nor told; what does not stand here is copied, since a lost ban costs more than a
    // question asked once more.
    if (!marks.readable && there == Kind::Right) return;
    std::string digest;
    if (was != Kind::Right || !Digest(old, tree, hash, digest)) {
        if (there != Kind::Right) UseOld(table, unit, "it cannot be read", quiet);
        return;
    }
    const std::string name = Utf8(unit), folder = Utf8(table.data);
    if (const Mark* mark = Find(marks, name, folder); mark && mark->digest == digest) {
        std::string state = mark->state;
        if (state == kTake) {
            TakeOld(table, marks, unit, tree, digest, hash, seams, quiet);
            return;
        }
        if (there == Kind::Absent && (state == kCopied || state == kDiffers || state == kDone)) {
            state = kGone;
            Record(marks, name, folder, digest, state, quiet);
            if (!quiet)
                UE_LOGW("data_home: %s was taken into %ls before and is not there -- a fresh one is used, and the "
                        "one in the mod's folder is left", Logged(unit).c_str(), table.data.c_str());
        }
        Pend(table, unit, tree, digest, state);
        return;
    }
    if (there == Kind::Wrong) {
        UseOld(table, unit, "something else stands at its place", quiet);
        return;
    }
    std::string state = tree ? kCopied : kDone;
    bool compare = true;
    if (there == Kind::Absent) {
        // A copy that fails beside a unit which appeared meanwhile (two games starting) is compared with it.
        if (const char* why = CopyIn(old, nw, tree, digest, hash, table.binding, seams)) {
            if (KindOf(nw, tree) != Kind::Right) {
                UseOld(table, unit, why, quiet);
                return;
            }
        } else {
            compare = false;
            if (!quiet)
                UE_LOGI("data_home: %s copied into %ls; the one in the mod's folder is left", Logged(unit).c_str(),
                        table.data.c_str());
        }
    }
    if (compare) {
        std::string other;
        if (!Digest(nw, tree, hash, other)) return;  // compared at a later start
        if (other != digest) state = kDiffers;
    }
    const bool marked = Record(marks, name, folder, digest, state, quiet);
    if (marked) Step(seams, 'd', marks.file);
    if (state == kDiffers) {
        if (!quiet)
            UE_LOGW("data_home: %s in %ls is in use; this install's differs and is not used%s", Logged(unit).c_str(),
                    table.data.c_str(), marked ? "" : " -- that cannot be marked, so it is not told");
        // Untold: at a later start what differs by use alone would read as another set to copy over this one.
        if (!marked) return;
    }
    Pend(table, unit, tree, digest, state);
}

// Whether a file can be made in `folder`; it goes with its handle.
bool Writable(const fs::path& folder) {
    const fs::path probe = folder / (L"multivoid.probe." + std::to_wstring(::GetCurrentProcessId()));
    const HANDLE h = ::CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    ::CloseHandle(h);
    return true;
}

bool Readable(const fs::path& folder) {
    std::error_code ec;
    fs::directory_iterator it(folder, ec);
    return !ec;
}

}  // namespace

Table Adopt(const std::wstring& modDir, const std::wstring& dataDir, HashFn hash, const std::string& binding,
            const Seams& seams, bool quiet) {
    Table table;
    table.mod = modDir;
    table.binding = binding;
    Marks marks = ReadMarks(modDir);
    if (!marks.readable && !quiet)
        UE_LOGW("data_home: %ls cannot be read -- nothing is compared with the mod's folder and the mark is not "
                "written over", marks.file.c_str());
    if (dataDir.empty() || !Readable(dataDir)) {
        table.pending.unusable = true;
        for (const Mark& m : marks.rows) {
            const std::wstring unit = Wide(m.unit);
            std::error_code ec;
            if (!unit.empty() && !Listed(table.pending.oldCopies, unit) && fs::exists(fs::path(modDir) / unit, ec))
                table.pending.oldCopies.push_back(unit);
        }
        if (!quiet)
            UE_LOGW("data_home: the data folder cannot be made or read -- everything is used from the mod's folder, "
                    "%zu part(s) of it an old copy", table.pending.oldCopies.size());
        return table;
    }
    table.data = dataDir;
    std::error_code ec;
    table.oneFolder = !modDir.empty() && fs::equivalent(modDir, dataDir, ec);
    if (table.oneFolder) return table;
    table.pending.readOnly = !Writable(dataDir);
    if (table.pending.readOnly && !quiet)
        UE_LOGW("data_home: %ls can be read and not written -- what is in it is used, and changes are not saved",
                dataDir.c_str());
    if (modDir.empty()) return table;
    SweepHalfCopies(dataDir);
    SweepHalfCopies(fs::path(dataDir) / kServersUnit);
    for (const wchar_t* unit : {kIniUnit, kContentServersUnit, kSeenPlayersUnit})
        TakeUnit(table, marks, unit, false, hash, seams, quiet);
    const fs::path servers = fs::path(modDir) / kServersUnit;
    if (KindOf(servers, true) == Kind::Absent) return table;
    std::vector<std::wstring> ids;
    for (fs::directory_iterator it(servers, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (it->is_directory(entry)) ids.push_back(it->path().filename().wstring());
    }
    if (!ec) {
        for (const std::wstring& id : ids) TakeUnit(table, marks, ServerUnit(id), true, hash, seams, quiet);
    } else if (KindOf(fs::path(dataDir) / kServersUnit, true) != Kind::Right) {
        UseOld(table, kServersUnit, "its server folders cannot be listed", quiet);
    } else if (!quiet) {
        // The data folder's own are the newer ones, so they stay in use.
        UE_LOGW("data_home: the server folders in the mod's folder cannot be listed -- the ones in %ls are used",
                dataDir.c_str());
    }
    return table;
}

Home HomeIn(const Table& table, std::wstring_view unit) {
    if (table.data.empty()) return {table.mod, Listed(table.pending.oldCopies, unit)};
    const std::wstring allServers = ServerUnit({});
    const bool aServer =
        unit.size() > allServers.size() && SameName(unit.substr(0, allServers.size()), allServers);
    const std::vector<std::wstring>& own = table.pending.fromMod;
    if (Listed(own, unit) || (aServer && Listed(own, kServersUnit))) return {table.mod, false};
    return {table.data, false};
}

home_seal::Rule SealRuleIn(const Table& table, std::wstring_view unit) {
    const Home home = HomeIn(table, unit);
    const bool judged = !home.oldCopy && !table.data.empty() && !table.oneFolder && home.folder == table.data;
    return {judged, home.oldCopy, table.binding};
}

bool Told(Table& table, const std::wstring& unit) {
    Marks marks = ReadMarks(table.mod);
    Mark* m = Find(marks, Utf8(unit), Utf8(table.data));
    if (!m || (m->state != kDiffers && m->state != kCopied)) return false;
    m->state = kDone;
    if (!WriteMarks(marks, false)) return false;
    for (std::vector<std::wstring>* list : {&table.pending.differ, &table.pending.copiedServers})
        list->erase(std::remove_if(list->begin(), list->end(),
                                   [&unit](const std::wstring& u) { return SameName(u, unit); }),
                    list->end());
    return true;
}

bool Answer(Table& table, bool take) {
    if (table.pending.gone.empty()) return false;
    Marks marks = ReadMarks(table.mod);
    const std::string folder = Utf8(table.data);
    for (const std::wstring& unit : table.pending.gone) {
        const std::string name = Utf8(unit);
        Mark* m = Find(marks, name, folder);
        if (!m) m = &marks.rows.emplace_back();
        *m = {name, folder, table.goneDigest[unit], take ? kTake : kFresh};
    }
    if (!WriteMarks(marks, false)) return false;
    table.pending.gone.clear();
    return true;
}

}  // namespace coop::data_home
