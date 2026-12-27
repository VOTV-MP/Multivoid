// coop/mod_data/place_record.cpp -- see coop/mod_data/place_record.h.

#include "coop/mod_data/place_record.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/mod_data/place_rules.h"
#include "coop/mod_data/this_pc.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <knownfolders.h>
#include <objbase.h>
#include <shlobj.h>

#include <cstdio>

namespace coop::place_record {
namespace {

using Json = nlohmann::ordered_json;
constexpr int kVersion = 1;
constexpr int kDeepest = 16;  // a record nests four deep; copying or writing a deeper value recurses

std::wstring Env(const wchar_t* name) {
    std::wstring out(32768, L'\0');
    const DWORD n = ::GetEnvironmentVariableW(name, out.data(), static_cast<DWORD>(out.size()));
    if (n == 0 || n >= out.size()) return {};
    out.resize(n);
    return out;
}

// The member `name` as a text; "" when there is none or it is no text.
std::string TextOf(const Json& object, const char* name) {
    const auto it = object.find(name);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::wstring Wide(const std::string& s) {
    std::wstring out;
    return coop::text::FromUtf8Strict(s.data(), s.size(), &out) ? out : std::wstring();
}

// A folder value of a row: "mod", or a path of an allowed form.
bool Folder(const Json& value, std::wstring& out) {
    if (!value.is_string()) return false;
    std::wstring w = Wide(value.get<std::string>());
    if (w != kModWord && place_rules::CheckForm(w) != place_rules::Refusal::None) return false;
    out = std::move(w);
    return true;
}

bool ChangeOf(const Json& value, Change& out) {
    if (!value.is_object() || !value.contains("to") || !Folder(value["to"], out.to)) return false;
    const std::string how = TextOf(value, "how");
    if (how == "bring") out.how = How::Bring;
    else if (how == "use") out.how = How::Use;
    else if (how == "start") out.how = How::Start;
    else return false;
    const auto key = value.find("key");
    if (key != value.end() && !key->is_boolean()) return false;
    out.key = key != value.end() && key->get<bool>();
    return true;
}

// This install's row from its JSON. A value that fails is left out and named in `bad`.
Row RowOf(const Json& object, std::string& bad) {
    Row row;
    const auto folder = [&](const char* name, std::wstring& out) {
        const auto it = object.find(name);
        if (it != object.end() && !Folder(*it, out)) bad = name;
    };
    folder("personal", row.personal);
    folder("downloaded", row.downloaded);
    folder("leaving", row.leaving);
    folder("leavingDownloaded", row.leavingDownloaded);
    if (const auto it = object.find("personalChange"); it != object.end()) {
        Change c;
        if (ChangeOf(*it, c)) row.personalChange = std::move(c);
        else bad = "personalChange";
    }
    if (const auto it = object.find("downloadedChange"); it != object.end()) {
        std::wstring to;
        if (it->is_object() && it->contains("to") && Folder((*it)["to"], to)) row.downloadedChange = std::move(to);
        else bad = "downloadedChange";
    }
    if (const auto it = object.find("undone"); it != object.end()) {
        Undone u;
        if (it->is_object() && it->contains("folder") && it->contains("to") && Folder((*it)["folder"], u.folder) &&
            Folder((*it)["to"], u.to))
            row.undone = std::move(u);
        else bad = "undone";
    }
    return row;
}

Json JsonOf(const std::wstring& mod, const Row& row) {
    Json o = Json::object();
    o["mod"] = coop::text::ToUtf8Exact(mod);
    const auto put = [&](const char* name, const std::wstring& value) {
        if (!value.empty()) o[name] = coop::text::ToUtf8Exact(value);
    };
    put("personal", row.personal);
    put("downloaded", row.downloaded);
    put("leaving", row.leaving);
    put("leavingDownloaded", row.leavingDownloaded);
    if (row.personalChange) {
        const Change& c = *row.personalChange;
        Json change = Json::object();
        change["to"] = coop::text::ToUtf8Exact(c.to);
        change["how"] = c.how == How::Bring ? "bring" : c.how == How::Use ? "use" : "start";
        if (c.key) change["key"] = true;
        o["personalChange"] = std::move(change);
    }
    if (row.downloadedChange) o["downloadedChange"] = Json{{"to", coop::text::ToUtf8Exact(*row.downloadedChange)}};
    if (row.undone)
        o["undone"] = Json{{"folder", coop::text::ToUtf8Exact(row.undone->folder)},
                           {"to", coop::text::ToUtf8Exact(row.undone->to)}};
    return o;
}

// The name a row is told apart by; "" for one that names none.
std::wstring RowMod(const Json& row) { return place_rules::Canonical(Wide(TextOf(row, "mod"))); }

// The file as a document. Status is Absent, Ok, OtherPc or BadRecord.
struct Document {
    Status      status = Status::Absent;
    Json        json;
    std::string why;
};

Document Load(const Place& at) {
    Document d;
    const auto bad = [&d](std::string why) {
        d.status = Status::BadRecord;
        d.why = std::move(why);
        return std::move(d);
    };
    const HANDLE h = ::CreateFileW(at.file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = ::GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return d;
        return bad("it does not open (error " + std::to_string(e) + ")");
    }
    std::string text(kMaxBytes + 1, '\0');
    size_t got = 0;
    bool read = true;
    while (got < text.size()) {
        DWORD n = 0;
        if (!::ReadFile(h, &text[got], static_cast<DWORD>(text.size() - got), &n, nullptr)) { read = false; break; }
        if (n == 0) break;
        got += n;
    }
    ::CloseHandle(h);
    if (!read) return bad("it does not read");
    if (got > kMaxBytes) return bad("over 64 KB");
    text.resize(got);
    bool tooDeep = false;
    d.json = Json::parse(
        text,
        [&tooDeep](int depth, Json::parse_event_t, Json&) {
            tooDeep = tooDeep || depth > kDeepest;
            return depth <= kDeepest;
        },
        /*allow_exceptions=*/false);
    if (tooDeep) return bad("nested too deep");
    if (d.json.is_discarded() || !d.json.is_object()) return bad("no JSON object");
    const auto version = d.json.find("version");
    if (version == d.json.end() || !version->is_number_integer() || *version != kVersion) return bad("another version");
    const auto rows = d.json.find("installs");
    if (rows == d.json.end() || !rows->is_array()) return bad("no list of installs");
    const std::string pc = TextOf(d.json, "pc");
    if (pc.empty()) return bad("no PC");
    // A file that names no machine counts only on a PC with no id of its own: brought from elsewhere, it
    // would order this install's files about.
    if (pc != at.pc && at.pc != "none") {
        d.status = Status::OtherPc;
        return d;
    }
    if (rows->size() > kMaxRows) return bad("over 32 rows");
    size_t mine = 0;
    for (const Json& row : *rows)
        if (!at.mod.empty() && RowMod(row) == at.mod) ++mine;
    if (mine > 1) return bad("two rows of this install");
    d.status = Status::Ok;
    return d;
}

bool MakeFolders(const std::wstring& folder) {
    const DWORD a = ::GetFileAttributesW(folder.c_str());
    if (a != INVALID_FILE_ATTRIBUTES) return (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const size_t sep = folder.find_last_of(L"\\/");
    if (sep == std::wstring::npos || sep <= 2) return ::CreateDirectoryW(folder.c_str(), nullptr) != 0;
    if (!MakeFolders(folder.substr(0, sep))) return false;
    return ::CreateDirectoryW(folder.c_str(), nullptr) != 0 || ::GetLastError() == ERROR_ALREADY_EXISTS;
}

std::wstring FolderOf(const std::wstring& file) {
    const size_t sep = file.find_last_of(L"\\/");
    return sep == std::wstring::npos ? std::wstring() : file.substr(0, sep);
}

bool Aside(const std::wstring& file) {
    SYSTEMTIME t{};
    ::GetLocalTime(&t);
    wchar_t stamp[32];
    std::swprintf(stamp, 32, L"%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const std::wstring base = FolderOf(file) + L"\\multivoid-places.unread-" + stamp;
    DWORD error = ERROR_ALREADY_EXISTS;
    for (unsigned n = 1; n < 100; ++n) {
        const std::wstring to = n == 1 ? base + L".json" : base + L"-" + std::to_wstring(n) + L".json";
        if (::MoveFileExW(file.c_str(), to.c_str(), 0)) {
            UE_LOGW("data_place: the record %s was not read -- kept as %s", place_rules::ForLog(file).c_str(),
                    place_rules::ForLog(to).c_str());
            return true;
        }
        error = ::GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) break;
    }
    UE_LOGW("data_place: the record %s could not be renamed aside (error %lu)", place_rules::ForLog(file).c_str(),
            error);
    return false;
}

}  // namespace

bool Row::Empty() const {
    return personal.empty() && downloaded.empty() && leaving.empty() && leavingDownloaded.empty() && !personalChange &&
           !downloadedChange && !undone;
}

std::wstring FileFor(const std::wstring& rigMark, const std::wstring& named, const std::wstring& localAppData) {
    if (!rigMark.empty() && !named.empty()) return named;
    return localAppData.empty() ? std::wstring() : localAppData + L"\\VotV\\Saved\\SaveGames\\multivoid-places.json";
}

bool RigStarted() { return !Env(L"VOTVCOOP_CAN_EPOCH").empty(); }

std::wstring FilePath() {
    PWSTR known = nullptr;
    std::wstring local;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known)) && known) local = known;
    if (known) ::CoTaskMemFree(known);
    return FileFor(Env(L"VOTVCOOP_CAN_EPOCH"), Env(L"VOTVCOOP_PLACES_FILE"), local);
}

std::string PcBinding() {
    std::string id = coop::this_pc::MachineId();
    const std::string bound = coop::this_pc::Binding("multivoid-places-binding-v1", id);
    if (!id.empty()) ::SecureZeroMemory(&id[0], id.size());
    return bound;
}

Reading Read(const Place& at) {
    Reading r;
    if (at.file.empty()) return r;
    const Document d = Load(at);
    r.status = d.status;
    r.why = d.why;
    if (d.status != Status::Ok) return r;
    for (const Json& object : d.json["installs"]) {
        const std::wstring mod = RowMod(object);
        if (!mod.empty() && mod == at.mod) {
            std::string bad;
            r.row = RowOf(object, bad);
            if (!bad.empty()) {
                r.status = Status::BadRow;
                r.why = "the value of " + bad;
            }
            continue;
        }
        const std::wstring downloaded = Wide(TextOf(object, "downloaded"));
        const std::wstring leaving = Wide(TextOf(object, "leavingDownloaded"));
        if (!mod.empty()) r.otherDownloads.push_back(downloaded.empty() || downloaded == kModWord ? mod : downloaded);
        if (!leaving.empty()) r.otherDownloads.push_back(leaving == kModWord ? mod : leaving);
    }
    return r;
}

Written Write(const Place& at, const Row* row, bool byOrder, bool flush) {
    if (at.file.empty() || at.mod.empty()) return Written::Failed;
    Document d = Load(at);
    if (d.status == Status::BadRecord || d.status == Status::OtherPc) {
        if (!byOrder) return Written::Refused;
        if (!Aside(at.file)) return Written::Failed;
        d.status = Status::Absent;
    }
    if (d.status == Status::Absent) d.json = Json{{"version", kVersion}, {"pc", at.pc}, {"installs", Json::array()}};
    if (at.pc != "none") d.json["pc"] = at.pc;

    const bool keep = row != nullptr && !row->Empty();
    Json rows = Json::array();
    bool placed = false;
    for (Json& object : d.json["installs"]) {
        if (RowMod(object) != at.mod) rows.push_back(std::move(object));
        else if (keep) { rows.push_back(JsonOf(at.mod, *row)); placed = true; }
    }
    if (keep && !placed) rows.push_back(JsonOf(at.mod, *row));
    if (rows.empty()) {
        if (::DeleteFileW(at.file.c_str())) return Written::Done;
        const DWORD e = ::GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return Written::Done;
        UE_LOGW("data_place: the empty record %s could not be removed (error %lu)",
                place_rules::ForLog(at.file).c_str(), e);
        return Written::Failed;
    }
    if (rows.size() > kMaxRows) return Written::Full;
    d.json["installs"] = std::move(rows);
    const std::string text = d.json.dump(1, ' ', false, Json::error_handler_t::replace) + "\n";
    if (text.size() > kMaxBytes) return Written::Full;
    const std::wstring folder = FolderOf(at.file);
    if (!folder.empty() && !MakeFolders(folder)) {
        const DWORD e = ::GetLastError();
        UE_LOGW("data_place: the folder %s could not be made (error %lu)", place_rules::ForLog(folder).c_str(), e);
        return Written::Failed;
    }
    const atomic_file::Result r = atomic_file::Write(
        at.file, text, atomic_file::Mode::Replace, flush ? atomic_file::Sync::ToDisk : atomic_file::Sync::Cached);
    if (r.ok()) return Written::Done;
    UE_LOGW("data_place: the record %s was not written: %s", place_rules::ForLog(at.file).c_str(),
            atomic_file::Describe(r).c_str());
    return Written::Failed;
}

Mutex::Mutex(const wchar_t* name, unsigned long waitMs) {
    handle_ = ::CreateMutexW(nullptr, FALSE, name);
    if (!handle_) return;
    const DWORD got = ::WaitForSingleObject(handle_, waitMs);
    held_ = got == WAIT_OBJECT_0 || got == WAIT_ABANDONED;
}

Mutex::~Mutex() {
    if (held_) ::ReleaseMutex(handle_);
    if (handle_) ::CloseHandle(handle_);
}

}  // namespace coop::place_record
