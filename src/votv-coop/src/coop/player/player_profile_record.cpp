// coop/player/player_profile_record.cpp -- see player_profile_record.h.

#include "player_profile_record.h"
#include "player_profile_files.h"  // co-located: what a profile file is

#include "coop/atomic_file/atomic_file.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <chrono>
#include <system_error>
#include <vector>

namespace coop::player_profile_store::record {
namespace {

namespace fs = std::filesystem;

// A record is a few lines; a longer file is not one.
constexpr DWORD kCap = 4096;

enum class Text { Present, Absent, Unanswered };

// The whole of the record file. Absent only when the system says there is no such file: every other failure to open or
// read it is no answer.
Text ReadText(const fs::path& file, std::string& out) {
    const HANDLE h = ::CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = ::GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? Text::Absent : Text::Unanswered;
    }
    char buf[kCap + 1];
    DWORD got = 0;
    const BOOL ok = ::ReadFile(h, buf, sizeof(buf), &got, nullptr);
    ::CloseHandle(h);
    if (!ok) return Text::Unanswered;
    out.assign(buf, got);
    return Text::Present;
}

// The record that `text` holds; false when it is none.
bool Parse(const std::string& text, Record& out) {
    if (text.size() > kCap) return false;
    Record r;
    std::string state;
    bool cut = false;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "state") state = value;
        else if (key == "cut") { r.cut = value; cut = true; }
        else if (key == "from") r.from = coop::text::FromUtf8Lossy(value.data(), value.size());
        else if (key == "adopt") r.adopt = value == "1";
        else if (key == "adopted") r.adopted = coop::text::FromUtf8Lossy(value.data(), value.size());
        else if (key == "told") r.told = value == "1";
    }
    if (state == "whole") r.state = Kind::Whole;
    else if (state == "behind") r.state = Kind::Behind;
    else if (state == "strangers") r.state = Kind::Strangers;
    else return false;
    if (r.state != Kind::Strangers && !cut) return false;  // a line cut off before its id is not a record
    out = std::move(r);
    return true;
}

}  // namespace

Folder Look(const fs::path& dir, bool quiet) {
    Folder f;
    if (dir.empty()) return f;
    std::string text;
    switch (ReadText(dir / kFileName, text)) {
    case Text::Unanswered:
        f.kind = Kind::Unanswered;
        return f;
    case Text::Present:
        if (Parse(text, f.record)) {
            f.kind = f.record.state;
            return f;
        }
        if (!quiet)
            UE_LOGW("player_profile: '%s' does not read as the record of a set -- taken as no record",
                    ue_wrap::log::Text((dir / kFileName).wstring()).c_str());
        break;
    case Text::Absent:
        break;
    }
    std::error_code ec;
    const fs::file_type is = fs::status(dir, ec).type();
    if (is == fs::file_type::not_found) return f;
    std::vector<fs::path> found;
    if (is != fs::file_type::directory || !files::ProfileFilesIn(dir, found)) {
        f.kind = Kind::Unanswered;
        return f;
    }
    for (const fs::path& file : found)
        if (files::IsProfile(file)) f.kind = Kind::Legacy;
    return f;
}

bool Write(const fs::path& dir, const Record& record, bool quiet) {
    if (dir.empty()) return false;
    std::string text;
    if (record.state == Kind::Whole) {
        text = "state=whole\ncut=" + record.cut + "\n";
        if (!record.adopted.empty())
            text += "adopted=" + coop::text::ToUtf8(record.adopted) + "\ntold=" + (record.told ? "1" : "0") + "\n";
    } else if (record.state == Kind::Behind) {
        text = "state=behind\nfrom=" + coop::text::ToUtf8(record.from) + "\ncut=" + record.cut +
               "\nadopt=" + (record.adopt ? "1" : "0") + "\n";
    } else if (record.state == Kind::Strangers) {
        text = "state=strangers\n";
    } else {
        return false;
    }
    const atomic_file::Result r =
        atomic_file::Write(dir / kFileName, text, atomic_file::Mode::Replace, atomic_file::Sync::ToDisk);
    if (!r.ok() && !quiet)
        UE_LOGW("player_profile: the record of '%s' could not be written (%s)", ue_wrap::log::Text(dir.wstring()).c_str(),
                atomic_file::Describe(r).c_str());
    return r.ok();
}

std::string NewCut() {
    static std::atomic<uint32_t> s_count{0};
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return std::to_string(ms) + "-" + std::to_string(s_count.fetch_add(1, std::memory_order_relaxed) + 1);
}

Record NewWhole() {
    Record r;
    r.state = Kind::Whole;
    r.cut = NewCut();
    return r;
}

}  // namespace coop::player_profile_store::record
