// coop/save/save_guard.cpp -- see coop/save/save_guard.h.

#include "coop/save/save_guard.h"

#include "coop/mod_data/place_mark.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/save_browser.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace coop::save_guard {

namespace {

// Once-per-process latch: a process hosts at most one coop session in practice;
// if it ever re-hosts, the pre-session snapshot from the first host start is the
// meaningful one (taken before ANY coop state existed).
std::atomic<bool> g_done{false};

// Bound disk use (ToPrune). An entry that fails at every start leaves no new complete backup, and the partial ones are
// then the only copies of the recent world.
constexpr size_t kKeepComplete = 3;
constexpr size_t kKeepPartial = 3;
constexpr size_t kKeepDays = 7;
constexpr uint64_t kSizeCap = 2ull << 30;

// The one folder of a backup that holds the guests' stored inventories, a folder per save inside.
constexpr wchar_t kInventoriesDir[] = L"multivoid-inventories";

// What a backup's directory ends with until every entry of the save directory is in it.
constexpr wchar_t kPartialSuffix[] = L"_partial";

bool IsPartial(const std::wstring& name) {
    const size_t n = std::size(kPartialSuffix) - 1;
    return name.size() >= n && name.compare(name.size() - n, n, kPartialSuffix) == 0;
}

// A backup of ours is named <YYYYMMDD>_<HHMMSS>, or that with the partial suffix.
bool IsOurName(const std::wstring& name) {
    constexpr size_t kStamp = 15, kAt = 8;
    if (name.size() != kStamp && !(name.size() == kStamp + std::size(kPartialSuffix) - 1 && IsPartial(name))) return false;
    for (size_t i = 0; i < kStamp; ++i)
        if (i == kAt ? name[i] != L'_' : (name[i] < L'0' || name[i] > L'9')) return false;
    return true;
}

std::wstring TimestampNow() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[32];
    swprintf(buf, 32, L"%04u%02u%02u_%02u%02u%02u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

// One file of a backup, or of what one would hold: its path under the backup, its size and its write time.
struct Item {
    std::wstring rel;
    uintmax_t bytes = 0;
    fs::file_time_type time{};
};

// Every file under `root`. False when it cannot be read to its end.
bool ListTree(const fs::path& root, std::vector<Item>& out) {
    std::error_code ec;
    bool whole = true;
    for (auto it = fs::recursive_directory_iterator(root, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code fec;
        if (!it->is_regular_file(fec)) {
            whole = whole && !fec;
            continue;
        }
        Item item{it->path().lexically_relative(root).generic_wstring()};
        item.bytes = fs::file_size(it->path(), fec);
        if (!fec) item.time = fs::last_write_time(it->path(), fec);
        if (fec) whole = false;
        else out.push_back(std::move(item));
    }
    return whole && !ec;
}

// Whether two listings name the same files, each of the same size and write time.
bool Same(std::vector<Item>& a, std::vector<Item>& b) {
    const auto byName = [](const Item& x, const Item& y) { return x.rel < y.rel; };
    std::sort(a.begin(), a.end(), byName);
    std::sort(b.begin(), b.end(), byName);
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Item& x, const Item& y) {
        return x.rel == y.rel && x.bytes == y.bytes && x.time == y.time;
    });
}

// `made` is the backup just written, which stays.
void PruneOld(const fs::path& backupRoot, const std::wstring& made) {
    std::error_code ec;
    std::vector<Backup> found;
    for (auto it = fs::directory_iterator(backupRoot, ec);
         !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code entryEc;
        const std::wstring name = it->path().filename().wstring();
        if (!IsOurName(name) || !it->is_directory(entryEc)) continue;
        std::vector<Item> held;
        ListTree(it->path(), held);
        Backup one{name};
        for (const Item& item : held) one.bytes += item.bytes;
        found.push_back(std::move(one));
    }
    for (const std::wstring& name : ToPrune(std::move(found), made)) {
        std::error_code rec;
        fs::remove_all(backupRoot / name, rec);
    }
}

// The newest complete backup under `root`, "" for none.
std::wstring NewestComplete(const fs::path& root) {
    std::error_code ec;
    std::wstring newest;
    for (auto it = fs::directory_iterator(root, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code entryEc;
        std::wstring name = it->path().filename().wstring();
        if (IsOurName(name) && !IsPartial(name) && it->is_directory(entryEc) && name > newest) newest = std::move(name);
    }
    return newest;
}

// One copy: what is missing from it is counted here and, unless `quiet`, said. With `list` set nothing is made or
// copied: what would be is listed, the targets being paths under an empty root.
struct Copy {
    bool quiet = false;
    bool whole = true;
    std::vector<Item>* list = nullptr;

    void Lost(const fs::path& what, const std::error_code& ec) {
        whole = false;
        if (!quiet)
            UE_LOGW("save_guard: copy of '%ls' failed (%s) -- the backup is not complete", what.filename().c_str(),
                    ec.message().c_str());
    }

    void Folder(const fs::path& to, std::error_code& ec) {
        if (!list) fs::create_directories(to, ec);
    }

    // A copy keeps the file's write time.
    void File(const fs::path& from, const fs::path& to, std::error_code& ec) {
        if (!list) {
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
            return;
        }
        Item item{to.generic_wstring()};
        item.bytes = fs::file_size(from, ec);
        if (!ec) item.time = fs::last_write_time(from, ec);
        if (!ec) list->push_back(std::move(item));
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
    copy.Folder(to, ec);
    if (ec) return;
    for (auto it = fs::recursive_directory_iterator(from, fs::directory_options::follow_directory_symlink, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const fs::path target = to / it->path().lexically_relative(from);
        std::error_code cec;
        if (it->is_directory(cec)) {
            if (HasMark(it->path()))
                it.disable_recursion_pending();
            else
                copy.Folder(target, cec);
        } else if (it->is_regular_file(cec) && !IsKeyFile(it->path()) && !IsRecordFile(it->path()))
            copy.File(it->path(), target, cec);
        if (cec) copy.Lost(it->path(), cec);
    }
}

}  // namespace

namespace {

// Every top-level entry EXCEPT coop_backup itself (never recurse into our own backups) and a
// `multivoid` folder, which build 397 left in SaveGames and which holds the password and the bans; so
// does a folder the player chose for his files, and the record that names it. A folder of inventories a restored backup
// left there is not a save either.
// Covers <slot>.sav, data.sav, b_*.sav, and the _bin\ asset dir. Best-effort per entry: a single
// failed copy warns but does not abort the rest -- a partial backup still beats none.
void CopyEntries(const fs::path& saves, const fs::path& into, size_t& files, uintmax_t& bytes, Copy& copy) {
    std::error_code ec;
    for (auto it = fs::directory_iterator(saves, ec);
         !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const fs::path p = it->path();
        if (p.filename() == L"coop_backup") continue;
        std::error_code cec;
        if (::_wcsicmp(p.filename().c_str(), L"multivoid") == 0) continue;
        if (::_wcsicmp(p.filename().c_str(), kInventoriesDir) == 0) continue;
        if (it->is_directory(cec)) {
            if (!HasMark(p)) CopyTree(p, into / p.filename(), copy, cec);
        } else if (it->is_regular_file(cec) && !IsKeyFile(p) && !IsRecordFile(p)) {
            const uintmax_t sz = fs::file_size(p, cec);
            copy.File(p, into / p.filename(), cec);
            if (!cec) { ++files; bytes += sz; }
        }
        if (cec) copy.Lost(p, cec);
    }
    if (ec) copy.Lost(saves, ec);
}

// A copied file is on disk when this returns with no error.
void FlushToDisk(const fs::path& file, std::error_code& ec) {
    const HANDLE h = ::CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE || !::FlushFileBuffers(h))
        ec = std::error_code(static_cast<int>(::GetLastError()), std::system_category());
    if (h != INVALID_HANDLE_VALUE) ::CloseHandle(h);
}

// The stored inventories of `sets`, each file flushed, under `into`\multivoid-inventories\<save>.
void CopySets(const std::vector<coop::player_profile_store::SetFiles>& sets, const fs::path& into, Copy& copy) {
    for (const auto& set : sets) {
        const fs::path dir = into / kInventoriesDir / set.slot;
        std::error_code ec;
        copy.Folder(dir, ec);
        if (ec) {
            copy.Lost(dir, ec);
            continue;
        }
        for (const fs::path& file : set.files) {
            std::error_code cec;
            const fs::path to = dir / file.filename();
            copy.File(file, to, cec);
            if (!cec && !copy.list) FlushToDisk(to, cec);
            if (cec) copy.Lost(file, cec);
        }
    }
}

}  // namespace

// Names of ours are zero-padded timestamps, so lexicographic sort == chronological. Complete and partial backups are
// counted apart: a run of partial backups never pushes a complete one out.
std::vector<std::wstring> ToPrune(std::vector<Backup> backups, const std::wstring& made) {
    std::erase_if(backups, [](const Backup& b) { return !IsOurName(b.name); });
    std::sort(backups.begin(), backups.end(), [](const Backup& a, const Backup& b) { return a.name > b.name; });
    std::vector<std::wstring> gone;
    std::vector<const Backup*> daily;  // newest first: kept for their day, and the only ones that go by size
    std::wstring lastDay;
    size_t complete = 0, partial = 0, days = 0;
    uint64_t total = 0;
    for (const Backup& b : backups) {
        const bool justMade = b.name == made;  // names are local time: a clock once ahead leaves later ones than it
        if (IsPartial(b.name)) {
            if (++partial > kKeepPartial && !justMade) gone.push_back(b.name);
            continue;
        }
        const std::wstring day = b.name.substr(0, 8);
        const bool newestOfDay = day != lastDay;
        if (newestOfDay) {
            lastDay = day;
            ++days;
        }
        if (++complete <= kKeepComplete || justMade) {
            total += b.bytes;
        } else if (newestOfDay && days <= kKeepDays) {
            total += b.bytes;
            daily.push_back(&b);
        } else {
            gone.push_back(b.name);
        }
    }
    while (total > kSizeCap && !daily.empty()) {
        total -= daily.back()->bytes;
        gone.push_back(daily.back()->name);
        daily.pop_back();
    }
    return gone;
}

bool CopySaves(const fs::path& saves, const fs::path& into, size_t& files, uintmax_t& bytes, bool quiet) {
    Copy copy{quiet};
    CopyEntries(saves, into, files, bytes, copy);
    return copy.whole;
}

Made BackUp(const fs::path& saves, const std::vector<coop::player_profile_store::SetFiles>& sets, bool setsListed,
            const fs::path& root, const std::wstring& stamp, bool quiet) {
    size_t files = 0;
    uintmax_t bytes = 0;
    if (const std::wstring newest = NewestComplete(root); !newest.empty() && setsListed) {
        std::vector<Item> want, held;
        Copy listing{/*quiet=*/true};
        listing.list = &want;
        CopyEntries(saves, fs::path(), files, bytes, listing);
        CopySets(sets, fs::path(), listing);
        if (listing.whole && ListTree(root / newest, held) && Same(want, held)) {
            if (!quiet)
                UE_LOGI("save_guard: the saves are as the newest backup '%ls' holds them -- no new one", newest.c_str());
            return Made::Unchanged;
        }
        files = 0;
        bytes = 0;
    }

    fs::path dst = root / (stamp + kPartialSuffix);
    std::error_code ec;
    fs::create_directories(dst, ec);
    if (ec) {
        if (!quiet)
            UE_LOGW("save_guard: cannot create backup dir '%ls' (%s) -- skipping", dst.c_str(), ec.message().c_str());
        return Made::Failed;
    }

    Copy copy{quiet};
    CopyEntries(saves, dst, files, bytes, copy);
    CopySets(sets, dst, copy);
    if (!setsListed) {
        copy.whole = false;
        if (!quiet) UE_LOGW("save_guard: a folder of stored inventories could not be listed -- the backup is not complete");
    }
    if (copy.whole) {
        fs::rename(dst, root / stamp, ec);
        if (!ec) dst = root / stamp;
        else if (!quiet) UE_LOGW("save_guard: the complete backup could not take its name (%s)", ec.message().c_str());
    }

    if (!quiet)
        UE_LOGI("save_guard: pre-session save backup%s -> '%ls' (%zu file(s), %.1f MB)", copy.whole ? "" : " NOT COMPLETE",
                dst.c_str(), files, static_cast<double>(bytes) / (1024.0 * 1024.0));
    PruneOld(root, dst.filename().wstring());
    return copy.whole ? Made::Whole : Made::Partial;
}

void BackupSaveOnSessionStart(const std::wstring& slot) {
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

    std::vector<coop::player_profile_store::SetFiles> sets;
    const bool listed = slot.empty() || coop::player_profile_store::SetsForBackup(slot, sets);
    BackUp(src, sets, listed, src / L"coop_backup", TimestampNow());
}

}  // namespace coop::save_guard
