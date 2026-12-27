// coop/save/save_guard.cpp -- see coop/save/save_guard.h.

#include "coop/save/save_guard.h"

#include "coop/mod_data/place_mark.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/save_browser.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <functional>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace coop::save_guard {

namespace {

// Once-per-process latch: a process hosts at most one coop session in practice;
// if it ever re-hosts, the pre-session snapshot from the first host start is the
// meaningful one (taken before ANY coop state existed).
std::atomic<bool> g_done{false};

// Bound disk use: the newest complete backups, and as many that are not whole. An entry that fails at every start leaves no
// new complete backup, and the partial ones are then the only copies of the recent world.
constexpr size_t kKeepComplete = 3;
constexpr size_t kKeepPartial = 3;

// What a backup's directory ends with until every entry of the save directory is in it.
constexpr wchar_t kPartialSuffix[] = L"_partial";

bool IsPartial(const std::wstring& name) {
    const size_t n = std::size(kPartialSuffix) - 1;
    return name.size() >= n && name.compare(name.size() - n, n, kPartialSuffix) == 0;
}

std::wstring TimestampNow() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[32];
    swprintf(buf, 32, L"%04u%02u%02u_%02u%02u%02u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

void PruneOld(const fs::path& backupRoot) {
    std::error_code ec;
    std::vector<std::wstring> names;
    for (auto it = fs::directory_iterator(backupRoot, ec);
         !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code entryEc;
        if (it->is_directory(entryEc)) names.push_back(it->path().filename().wstring());
    }
    for (const std::wstring& name : ToPrune(std::move(names))) {
        std::error_code rec;
        fs::remove_all(backupRoot / name, rec);
    }
}

// One copy: what is missing from it is counted here and, unless `quiet`, said.
struct Copy {
    bool quiet = false;
    bool whole = true;

    void Lost(const fs::path& what, const std::error_code& ec) {
        whole = false;
        if (!quiet)
            UE_LOGW("save_guard: copy of '%ls' failed (%s) -- the backup is not complete", what.filename().c_str(),
                    ec.message().c_str());
    }
};

// Every file of the player's key, whatever follows the name: the key, a set-aside one, a temporary. A
// backup is a folder people send, so none goes into it, wherever it lies.
bool IsKeyFile(const fs::path& file) {
    static constexpr wchar_t kStem[] = L"multivoid_identity";
    return ::_wcsnicmp(file.filename().c_str(), kStem, sizeof(kStem) / sizeof(kStem[0]) - 1) == 0;
}

// The record of the chosen folders, its asides and temporaries.
bool IsRecordFile(const fs::path& file) {
    static constexpr wchar_t kStem[] = L"multivoid-places";
    return ::_wcsnicmp(file.filename().c_str(), kStem, sizeof(kStem) / sizeof(kStem[0]) - 1) == 0;
}

// A folder that keeps, or kept, a player's own files: it holds the mark.
bool HasMark(const fs::path& folder) {
    std::error_code ec;
    return fs::exists(folder / coop::place_mark::kFileName, ec);
}

// The tree under `from`, made under `to`, without the key's files, the record and the player's own folders.
// A file that fails is counted as lost and the rest goes on. A folder that is a link is copied as what it leads to.
void CopyTree(const fs::path& from, const fs::path& to, Copy& copy, std::error_code& ec) {
    fs::create_directories(to, ec);
    if (ec) return;
    for (auto it = fs::recursive_directory_iterator(from, fs::directory_options::follow_directory_symlink, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const fs::path target = to / it->path().lexically_relative(from);
        std::error_code cec;
        if (it->is_directory(cec)) {
            if (HasMark(it->path()))
                it.disable_recursion_pending();
            else
                fs::create_directories(target, cec);
        } else if (it->is_regular_file(cec) && !IsKeyFile(it->path()) && !IsRecordFile(it->path()))
            fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing, cec);
        if (cec) copy.Lost(it->path(), cec);
    }
}

}  // namespace

// Which of the backup directories go. Names are zero-padded timestamps, so lexicographic sort == chronological. The two
// kinds are counted apart: a run of partial backups never pushes a complete one out.
std::vector<std::wstring> ToPrune(std::vector<std::wstring> names) {
    std::sort(names.begin(), names.end(), std::greater<>());
    std::vector<std::wstring> gone;
    size_t complete = 0, partial = 0;
    for (std::wstring& name : names) {
        const bool kept = IsPartial(name) ? ++partial <= kKeepPartial : ++complete <= kKeepComplete;
        if (!kept) gone.push_back(std::move(name));
    }
    return gone;
}

bool CopySaves(const fs::path& saves, const fs::path& into, size_t& files, uintmax_t& bytes, bool quiet) {
    // Every top-level entry EXCEPT coop_backup itself (never recurse into our own backups) and a
    // `multivoid` folder, which build 397 left in SaveGames and which holds the password and the bans; so
    // does a folder the player chose for his files, and the record that names it.
    // Covers <slot>.sav, data.sav, b_*.sav, and the _bin\ asset dir. Best-effort per entry: a single
    // failed copy warns but does not abort the rest -- a partial backup still beats none.
    Copy copy{quiet};
    std::error_code ec;
    for (auto it = fs::directory_iterator(saves, ec);
         !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const fs::path p = it->path();
        if (p.filename() == L"coop_backup") continue;
        std::error_code cec;
        if (::_wcsicmp(p.filename().c_str(), L"multivoid") == 0) continue;
        if (it->is_directory(cec)) {
            if (!HasMark(p)) CopyTree(p, into / p.filename(), copy, cec);
        } else if (it->is_regular_file(cec) && !IsKeyFile(p) && !IsRecordFile(p)) {
            const uintmax_t sz = fs::file_size(p, cec);
            fs::copy_file(p, into / p.filename(), fs::copy_options::overwrite_existing, cec);
            if (!cec) { ++files; bytes += sz; }
        }
        if (cec) copy.Lost(p, cec);
    }
    if (ec) copy.Lost(saves, ec);
    return copy.whole;
}

void BackupSaveOnSessionStart() {
    // The engine's answer, kept from its one game-thread ask at boot (this runs on the bringup thread). Unanswered, the
    // backup is skipped and left for the next session start: the once-per-process latch is taken only with a directory.
    const fs::path src = fs::path(ue_wrap::save_browser::SaveGamesDir());
    if (src.empty()) {
        UE_LOGW("save_guard: the SaveGames directory is not known yet -- skipping the pre-session save backup this start");
        return;
    }
    bool expected = false;
    if (!g_done.compare_exchange_strong(expected, true)) return;  // once per process

    std::error_code ec;
    if (!fs::exists(src, ec) || !fs::is_directory(src, ec)) {
        UE_LOGW("save_guard: SaveGames dir '%ls' not found -- skipping backup "
                "(new game / no save yet?)", src.c_str());
        return;
    }

    const fs::path backupRoot = src / L"coop_backup";
    const std::wstring stamp = TimestampNow();
    fs::path dst = backupRoot / (stamp + kPartialSuffix);
    fs::create_directories(dst, ec);
    if (ec) {
        UE_LOGW("save_guard: cannot create backup dir '%ls' (%s) -- skipping",
                dst.c_str(), ec.message().c_str());
        return;
    }

    size_t files = 0;
    uintmax_t bytes = 0;
    const bool whole = CopySaves(src, dst, files, bytes);
    if (whole) {
        fs::rename(dst, backupRoot / stamp, ec);
        if (!ec) dst = backupRoot / stamp;
        else UE_LOGW("save_guard: the complete backup could not take its name (%s)", ec.message().c_str());
    }

    UE_LOGI("save_guard: pre-session save backup%s -> '%ls' (%zu file(s), %.1f MB)", whole ? "" : " NOT COMPLETE",
            dst.c_str(), files, static_cast<double>(bytes) / (1024.0 * 1024.0));
    PruneOld(backupRoot);
}

}  // namespace coop::save_guard
