// coop/save/save_guard_selftest.cpp -- the selftest of the save backup (coop/save/save_guard.h):
// which backups are pruned, and the copy: on a scratch tree of made-up files, the mod's data folder gives
// the backup the players' saved inventories and nothing else, taken from the folder named and not from a
// folder called so among the saves, and no file of a key arrives from anywhere.

#include "coop/save/save_guard.h"

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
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

// Newer partial backups leave every complete one, and only the newest three of them stay.
bool PruneHolds() {
    using Names = std::vector<std::wstring>;
    return ToPrune({L"20260101_000000", L"20260102_000000", L"20260103_000000"}).empty() &&
           ToPrune({L"20260104_000000", L"20260101_000000", L"20260103_000000", L"20260102_000000"}) ==
               Names{L"20260101_000000"} &&
           ToPrune({L"20260101_000000", L"20260102_000000_partial", L"20260103_000000_partial",
                    L"20260104_000000_partial", L"20260105_000000_partial"}) == Names{L"20260102_000000_partial"};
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
                                L"multivoid/multivoid_servers/s/bans.json"})
        planted = Put(saves / file) && planted;
    // A data folder outside the saves, as a game run with another saves folder leaves it.
    const fs::path elsewhere = scratch / L"data";
    for (const wchar_t* file : {L"coop_players/slot/other.json", L"multivoid.ini", L"multivoid_identity.key"})
        planted = Put(elsewhere / file) && planted;
    const fs::path away = scratch / L"backup-away";
    fs::create_directories(into, ec);
    fs::create_directories(away, ec);

    size_t files = 0;
    uintmax_t bytes = 0;
    const bool whole = CopySaves(saves, saves / L"multivoid", into, files, bytes);
    const bool wholeAway = CopySaves(saves, elsewhere, away, files, bytes);
    // A folder that stands where a file has to go: the copy goes on and says that it is not whole.
    const fs::path blocked = scratch / L"blocked";
    fs::create_directories(blocked / L"a.sav", ec);
    const bool partSaid = !CopySaves(saves, saves / L"multivoid", blocked, files, bytes, true) &&
                          fs::is_regular_file(blocked / L"_bin/b.sav", ec);

    const std::vector<std::wstring> want = {L"_bin/b.sav", L"a.sav", L"multivoid.old/coop_players/slot/guid.json",
                                            L"multivoid/coop_players/slot/guid.json"};
    const std::vector<std::wstring> wantAway = {L"_bin/b.sav", L"a.sav", L"multivoid.old/coop_players/slot/guid.json",
                                                L"multivoid/coop_players/slot/other.json"};
    const std::vector<std::wstring> got = FilesUnder(into);
    const bool awayRight = FilesUnder(away) == wantAway;
    fs::remove_all(scratch, ec);
    if (planted && got == want && awayRight && whole && wholeAway && partSaid) {
        UE_LOGI("save_guard selftest: PASS -- a backup holds the saves and the saved inventories, no key and no setting");
        return true;
    }
    UE_LOGE("save_guard selftest FAIL: the scratch tree was %s, the backup holds %zu file(s) instead of %zu, "
            "the one of a data folder elsewhere is %s, a copy %s whole, a blocked one %s",
            planted ? "planted" : "not planted", got.size(), want.size(), awayRight ? "right" : "wrong",
            whole && wholeAway ? "is" : "is not", partSaid ? "is said" : "is not said");
    return false;
}

}  // namespace coop::save_guard
