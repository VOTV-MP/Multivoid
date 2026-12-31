// coop/save/save_guard_selftest.cpp -- the selftest of the save backup (coop/save/save_guard.h):
// which backups are pruned, and the copy: on a scratch tree of made-up files, a `multivoid` folder among
// the saves stays out, and no file of a key arrives from anywhere.

#include "coop/save/save_guard.h"

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace coop::save_guard {
namespace {

namespace fs = std::filesystem;

constexpr const wchar_t* kScratchPrefix = L"multivoid.selftest-saveguard.";

bool AllDigits(const std::wstring& s) {
    if (s.empty() || s.size() > 10) return false;
    for (const wchar_t c : s) {
        if (c < L'0' || c > L'9') return false;
    }
    return true;
}

// Scratch folders of runs that are gone (a kill inside a selftest) are removed whole.
void SweepDeadScratch(const std::wstring& dir) {
    const std::wstring prefix = kScratchPrefix;
    WIN32_FIND_DATAW fd{};
    HANDLE h = ::FindFirstFileW((dir + L"\\" + prefix + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        const std::wstring name = fd.cFileName;
        if (name.size() <= prefix.size() || name.compare(0, prefix.size(), prefix) != 0) continue;
        const std::wstring digits = name.substr(prefix.size());
        if (!AllDigits(digits)) continue;
        const unsigned long long id = std::stoull(digits);
        if (id > 0xFFFFFFFFull) continue;
        if (atomic_file::ProcessRunning(static_cast<unsigned long>(id))) continue;
        std::error_code ec;
        fs::remove_all(fs::path(dir) / name, ec);
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
}

bool Put(const fs::path& file) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out << "made up";
    return out.good();
}

// Every file under `root`, as its path from there, sorted.
std::vector<std::wstring> FilesUnder(const fs::path& root) {
    std::vector<std::wstring> found;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code fec;
        if (it->is_regular_file(fec)) found.push_back(it->path().lexically_relative(root).generic_wstring());
    }
    std::sort(found.begin(), found.end());
    return found;
}

// Newer partial backups leave every complete one, and only the newest three of them stay; a day's newest stays beside
// the newest three, seven days of them, until the size cap; the newest three never go by size; a folder that is not
// named as ours is never given back.
bool PruneHolds() {
    using Names = std::vector<std::wstring>;
    const auto goes = [](std::vector<std::wstring> names, uint64_t bytes) {
        std::vector<Backup> backups;
        for (std::wstring& name : names) backups.push_back({std::move(name), bytes});
        Names gone = ToPrune(std::move(backups));
        std::sort(gone.begin(), gone.end());
        return gone;
    };
    constexpr uint64_t kBig = 1ull << 31;
    const Names days = {L"20260101_000000", L"20260102_000000", L"20260103_000000", L"20260104_000000",
                        L"20260105_000000", L"20260106_000000", L"20260107_000000", L"20260108_000000"};
    return goes({L"20260101_000000", L"20260102_000000_partial", L"20260103_000000_partial", L"20260104_000000_partial",
                 L"20260105_000000_partial"}, 1) == Names{L"20260102_000000_partial"} &&
           goes({L"my saves", L"20260101_000000-copy", L"20260101", L"2026010a_000000", L"20260101_000000_partial2"},
                kBig).empty() &&
           goes({L"20260101_000000", L"20260102_000000", L"20260103_000000"}, kBig).empty() &&
           goes(days, 1) == Names{L"20260101_000000"} &&
           // A second backup of a day that is not one of the newest three goes.
           goes({L"20260101_000000", L"20260101_010000", L"20260102_000000", L"20260103_000000", L"20260104_000000"}, 1) ==
               Names{L"20260101_000000"} &&
           // Past the cap the daily ones go, the oldest first; the newest three stay.
           goes({L"20260101_000000", L"20260102_000000", L"20260103_000000", L"20260104_000000", L"20260105_000000"},
                kBig) == Names{L"20260101_000000", L"20260102_000000"} &&
           goes({L"20260101_000000", L"20260102_000000", L"20260103_000000", L"20260104_000000", L"20260105_000000"},
                500ull << 20) == Names{L"20260101_000000"} &&
           // The one just made stays with a clock once ahead: not among the newest three, and past the cap.
           ToPrune({{L"20270101_000000", kBig}, {L"20270102_000000", kBig}, {L"20270103_000000", kBig},
                    {L"20260101_000000", kBig}},
                   L"20260101_000000")
               .empty() &&
           ToPrune({{L"20270101_000000_partial", 1}, {L"20270102_000000_partial", 1}, {L"20270103_000000_partial", 1},
                    {L"20260101_000000_partial", 1}},
                   L"20260101_000000_partial")
               .empty();
}

// BackUp on a scratch tree: a whole backup with the inventories and the files' write times; the same files again make
// none; a changed save or a changed inventory makes one; a folder that is not ours stays.
bool BackUpHolds(const fs::path& scratch) {
    const fs::path saves = scratch / L"saves-again", root = scratch / L"root", set = scratch / L"set" / L"guid.json";
    std::error_code ec;
    if (!Put(saves / L"a.sav") || !Put(set) || !Put(root / L"my saves" / L"a.sav")) return false;
    const auto past = fs::file_time_type::clock::now() - std::chrono::hours(48);
    fs::last_write_time(saves / L"a.sav", past, ec);
    const std::vector<coop::player_profile_store::SetFiles> sets = {{L"s", {set}}};
    const auto back = [&](const wchar_t* stamp) { return BackUp(saves, sets, true, root, stamp, /*quiet=*/true); };
    if (back(L"20260101_000000") != Made::Whole) return false;
    const fs::path first = root / L"20260101_000000";
    if (!fs::is_regular_file(first / L"multivoid-inventories" / L"s" / L"guid.json", ec) ||
        fs::last_write_time(first / L"a.sav", ec) != fs::last_write_time(saves / L"a.sav", ec))
        return false;
    if (back(L"20260101_000001") != Made::Unchanged || fs::exists(root / L"20260101_000001", ec)) return false;
    fs::last_write_time(set, past, ec);
    if (back(L"20260101_000002") != Made::Whole) return false;
    fs::last_write_time(saves / L"a.sav", past - std::chrono::hours(1), ec);
    return back(L"20260101_000003") == Made::Whole && fs::is_regular_file(root / L"my saves" / L"a.sav", ec);
}

// What does not count as unchanged: a file gone, the same file with another size at the same write time. A copy that
// fails leaves only a partial backup, a partial one is nothing to be unchanged from, and the backup just made stays.
bool BackUpRefuses(const fs::path& scratch) {
    const fs::path saves = scratch / L"saves-refused", root = scratch / L"root-refused", last = saves / L"z.sav";
    std::error_code ec;
    if (!Put(saves / L"a.sav")) return false;
    const auto back = [&](const fs::path& into, const wchar_t* stamp, bool setsListed) {
        return BackUp(saves, {}, setsListed, into, stamp, /*quiet=*/true);
    };
    // The file that goes sorts last, so a listing cut short at it would still match.
    if (back(root, L"20260101_000000", true) != Made::Whole || !Put(last) ||
        back(root, L"20260101_000001", true) != Made::Whole)
        return false;
    fs::rename(last, scratch / L"z-gone.sav", ec);
    if (ec || back(root, L"20260101_000002", true) != Made::Whole) return false;

    const auto time = fs::last_write_time(saves / L"a.sav", ec);
    bool longer = false;
    {
        std::ofstream out(saves / L"a.sav", std::ios::binary);
        out << "made up, and longer";
        longer = out.good();
    }
    fs::last_write_time(saves / L"a.sav", time, ec);
    if (!longer || ec || back(root, L"20260101_000003", true) != Made::Whole) return false;

    const fs::path cut = scratch / L"root-held";
    const HANDLE held = ::CreateFileW((saves / L"a.sav").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    const Made made = back(cut, L"20260101_000000", true);
    if (held == INVALID_HANDLE_VALUE || !::CloseHandle(held) || made != Made::Partial ||
        fs::exists(cut / L"20260101_000000", ec) || !fs::is_directory(cut / L"20260101_000000_partial", ec))
        return false;

    const fs::path unlisted = scratch / L"root-unlisted";
    if (back(unlisted, L"20260101_000000", false) != Made::Partial ||
        back(unlisted, L"20260101_000001", true) != Made::Whole)
        return false;

    // Seven days of backups dated after this one, as a clock once ahead leaves them: the one just made stays.
    const fs::path ahead = scratch / L"root-ahead";
    for (wchar_t day = L'1'; day <= L'7'; ++day)
        if (!Put(ahead / (std::wstring(L"2027010") + day + L"_000000") / L"old.sav")) return false;
    return back(ahead, L"20260101_000000", true) == Made::Whole && fs::is_directory(ahead / L"20260101_000000", ec);
}

}  // namespace

bool RunSelftest() {
    if (!PruneHolds()) {
        UE_LOGE("save_guard selftest FAIL: which backups are pruned");
        return false;
    }
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGI("save_guard selftest: skipped -- no data folder");
        return true;
    }
    SweepDeadScratch(dataDir);
    const fs::path scratch = fs::path(dataDir) / (std::wstring(kScratchPrefix) + std::to_wstring(::GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(scratch, ec);
    const fs::path saves = scratch / L"saves";
    const fs::path into = scratch / L"backup";
    bool planted = true;
    for (const wchar_t* file : {L"multivoid/multivoid_identity.key", L"multivoid/multivoid_identity.key.foreign-x",
                                L"multivoid/multivoid_identity.key.1.tmp", L"multivoid/coop_players/slot/guid.json",
                                L"multivoid.old/multivoid_identity.key", L"multivoid.old/coop_players/slot/guid.json",
                                L"multivoid - Copy/multivoid_identity.key", L"multivoid_identity.key",
                                L"_bin/deep/Multivoid_Identity_0123.key.1.tmp", L"a.sav", L"_bin/b.sav",
                                L"coop_backup/old/c.sav", L"multivoid/multivoid.ini",
                                L"multivoid/content_servers.txt", L"multivoid/multivoid-players.txt",
                                L"multivoid/multivoid_servers/s/bans.json",
                                L"multivoid-places.json", L"multivoid-places.json.1.tmp",
                                L"multivoid-places.unread-1.json", L"_bin/multivoid-places.json",
                                L"mine/multivoid-place.txt", L"mine/multivoid.ini",
                                L"_bin/deep/mine/multivoid-place.txt", L"_bin/deep/mine/coop_players/s/g.json"})
        planted = Put(saves / file) && planted;
    fs::create_directories(into, ec);

    size_t files = 0;
    uintmax_t bytes = 0;
    const bool whole = CopySaves(saves, into, files, bytes);
    // A folder that stands where a file has to go: the copy goes on and says that it is not whole.
    const fs::path blocked = scratch / L"blocked";
    fs::create_directories(blocked / L"a.sav", ec);
    const bool partSaid = !CopySaves(saves, blocked, files, bytes, true) &&
                          fs::is_regular_file(blocked / L"_bin/b.sav", ec);
    const bool again = BackUpHolds(scratch) && BackUpRefuses(scratch);

    const std::vector<std::wstring> want = {L"_bin/b.sav", L"a.sav", L"multivoid.old/coop_players/slot/guid.json"};
    const std::vector<std::wstring> got = FilesUnder(into);
    fs::remove_all(scratch, ec);
    if (planted && got == want && whole && partSaid && again) {
        UE_LOGI("save_guard selftest: PASS -- a backup holds the game's saves, no key, no multivoid folder, no record "
                "and no folder of the player's files");
        return true;
    }
    UE_LOGE("save_guard selftest FAIL: the scratch tree was %s, the backup holds %zu file(s) instead of %zu, "
            "a copy %s whole, a blocked one %s, the backups %s", planted ? "planted" : "not planted", got.size(),
            want.size(), whole ? "is" : "is not", partSaid ? "is said" : "is not said",
            again ? "hold" : "do not hold");
    return false;
}

}  // namespace coop::save_guard
