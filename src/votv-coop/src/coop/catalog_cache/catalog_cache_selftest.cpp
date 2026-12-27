// coop/catalog_cache/catalog_cache_selftest.cpp -- the boot selftest of the cache, on caches of its own in a scratch folder
// of this process: a name and its file, what goes first past the bound, a file too long, what DeleteOwn takes beside a
// stranger's file, a work folder and a link. What this PC does not let be set up is skipped with a line, never a FAIL.

#include "coop/catalog_cache/catalog_cache.h"

#include "cache.h"
#include "cache_files.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/mod_data/data_place.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>

#include <cstddef>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <mutex>
#include <system_error>

namespace coop::catalog_cache {
namespace {

namespace fs = std::filesystem;

constexpr const wchar_t* kScratchPrefix = L"multivoid.selftest-catalog.";
constexpr unsigned long kNoProcess = 0xFFFFFFF0ul;   // no process has this id

struct Checker {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        UE_LOGE("catalog_cache selftest FAIL: %s", what);
    }
};

// ---- the disk, by hand ----

bool Stands(const std::wstring& path) {
    files::Listed entry;
    return files::Stat(path, entry);
}

bool Put(const std::wstring& path) {
    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    const bool ok = ::WriteFile(h, "x", 1, &wrote, nullptr) && wrote == 1;
    ::CloseHandle(h);
    return ok;
}

// A junction `link` onto the folder `target`, both in the long form. False where this PC does not let one be made.
bool MakeJunction(const std::wstring& link, const std::wstring& target) {
    struct MountPoint {
        DWORD tag;
        WORD  length, reserved, substituteOffset, substituteLength, printOffset, printLength;
        WCHAR path[1];
    };
    if (target.compare(0, 4, L"\\\\?\\") != 0 || target.compare(0, 8, L"\\\\?\\UNC\\") == 0) return false;
    const std::wstring print = target.substr(4), substitute = L"\\??\\" + print;
    if (!::CreateDirectoryW(link.c_str(), nullptr)) return false;
    const HANDLE h = ::CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                   FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const size_t substituteBytes = substitute.size() * sizeof(WCHAR), printBytes = print.size() * sizeof(WCHAR);
    std::vector<uint8_t> raw(offsetof(MountPoint, path) + substituteBytes + printBytes + 2 * sizeof(WCHAR), 0);
    auto* const data = reinterpret_cast<MountPoint*>(raw.data());
    data->tag = IO_REPARSE_TAG_MOUNT_POINT;
    data->length = static_cast<WORD>(raw.size() - offsetof(MountPoint, substituteOffset));
    data->substituteLength = static_cast<WORD>(substituteBytes);
    data->printOffset = static_cast<WORD>(substituteBytes + sizeof(WCHAR));
    data->printLength = static_cast<WORD>(printBytes);
    uint8_t* const names = raw.data() + offsetof(MountPoint, path);
    std::memcpy(names, substitute.data(), substituteBytes);
    std::memcpy(names + data->printOffset, print.data(), printBytes);
    DWORD returned = 0;
    const BOOL ok = ::DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, raw.data(), static_cast<DWORD>(raw.size()), nullptr, 0,
                                      &returned, nullptr);
    ::CloseHandle(h);
    return ok != 0;
}

// ---- the names ----

void TestNames(Checker& check) {
    check(SiteHash("!") == 33 && SiteHash("$mile") == 5626603 && SiteHash("gordon") == 4094198 &&
              SiteHash("&uni_rejsyg_v1sc") == 13777500,
          "the hash is the site's");
    const char* const names[] = {"!", "$mile", "@ss@ssin2", "[kiss]ace", "=pc=", "57th platoon", "Gordon", "gordon",
                                 "abcdefghijklmnopqrstuvwxyz012345"};
    const Kind kinds[] = {Kind::Small, Kind::Large, Kind::Model, Kind::Textures};
    bool round = true;
    for (const char* name : names) {
        for (const Kind kind : kinds) {
            const Key key{name, 923667982ull, kind};
            const std::wstring rel = files::RelOf(key);
            Key back;
            round = round && rel.size() > 3 && rel.substr(0, 2) == files::BucketOf(name) && rel[2] == L'\\' &&
                    files::ParseKept(std::wstring_view(rel).substr(3), back) && back.name == name && back.date == key.date &&
                    back.kind == kind;
        }
    }
    check(round, "a name, date and kind come back from the file name");
    check(files::RelOf(Key{"Gordon", 1, Kind::Small}) != files::RelOf(Key{"gordon", 1, Kind::Small}) &&
              files::RelOf(Key{"a", 0, Kind::Model}) == L"01\\61-0.m" &&
              files::RelOf(Key{"a", ~0ull, Kind::Textures}) == L"01\\61-ffffffffffffffff.t",
          "case is kept apart, and a date is written whole");
    Key out;
    unsigned long pid = 0;
    bool refused = true;
    for (const wchar_t* bad : {L"61-1.x", L"61-01.s", L"6-1.s", L"6G-1.s", L"6A-1.s", L"61-1.s.bak", L"61.s", L"-1.s",
                               L"61-.s", L"61-10000000000000000.s", L"list.models", L"notes.txt", L""})
        refused = refused && !files::ParseKept(bad, out);
    check(refused, "a name of another shape is not the cache's");
    check(files::ParseTemp(L"61-1.s.12.tmp", false, pid) && pid == 12 && files::ParseTemp(L"list.state.7.tmp", true, pid) &&
              !files::ParseTemp(L"notes.txt.7.tmp", false, pid) && !files::ParseTemp(L"61-1.s.tmp", false, pid) &&
              !files::ParseTemp(L"61-1.s.7.tmp", true, pid),
          "atomic_file's temporaries are told by their names");
    check(files::ParseWork(L"work-12-3", pid) && pid == 12 && !files::ParseWork(L"work-12", pid) &&
              !files::ParseWork(L"work-a-1", pid) && !files::ParseWork(L"work-1-", pid),
          "a work folder is told by its name");
    check(files::IsBucket(L"00") && files::IsBucket(L"1f") && !files::IsBucket(L"20") && !files::IsBucket(L"ff"),
          "there are 32 folders");
}

void TestPlan(Checker& check) {
    const std::vector<Kept> kept = {{L"a.s", 10, 1, kRankSmall}, {L"b.m", 10, 5, kRankLarge}, {L"c.l", 10, 2, kRankLarge},
                                    {L"list.models", 10, 0, kRankList}, {L"d.s", 10, 3, kRankSmall}};
    check(PlanEviction(kept, 50, L"").empty(), "nothing goes within the bound");
    check(PlanEviction(kept, 30, L"") == std::vector<std::wstring>{L"c.l", L"b.m"},
          "models and large pictures go first, the least recently used first");
    check(PlanEviction(kept, 20, L"") == std::vector<std::wstring>{L"c.l", L"b.m", L"a.s"}, "then small ones");
    check(PlanEviction(kept, 0, L"b.m") == std::vector<std::wstring>{L"c.l", L"a.s", L"d.s"},
          "a list and the file just written stay");
}

// ---- on the disk ----

void TestCache(Checker& check, const std::wstring& root) {
    const std::wstring dir = root + L"\\plain";
    const std::wstring model = files::RelOf(Key{"gordon", 1, Kind::Model});
    const std::wstring small1 = files::RelOf(Key{"gordon", 1, Kind::Small});
    const std::wstring small2 = files::RelOf(Key{"$mile", 1, Kind::Small});
    const std::string forty(40, 'x');
    std::string got;
    Cache cache(dir, 100);
    check(cache.Keep(model, forty) && cache.Read(model, 100, got) && got == forty, "a file is kept and read");
    check(cache.Keep(small1, forty) && cache.Keep(small2, forty), "and more past the bound");
    check(!cache.Read(model, 100, got) && cache.Read(small1, 100, got) && cache.Read(small2, 100, got),
          "the model went, the small pictures stayed");
    check(cache.Count().files == 2 && cache.Count().bytes == 80, "the totals are the index's");
    check(!cache.Read(small1, 39, got) && got.empty() && !cache.Read(small1, 100, got),
          "a file longer than asked for is deleted");
    check(cache.Keep(files::RelOf(ListFile::State), forty) && cache.Count().files == 2, "a list is kept and counted");
    Cache again(dir, 100);
    check(again.Count().files == 2 && again.Count().bytes == 80, "another run of the folder finds the same");
    again.Clear();
    check(again.Count().files == 0 && !Stands(dir + L"\\" + small2) && !Stands(dir + L"\\list.state"), "Clear deletes all");
    Cache off(std::wstring(), 100);
    check(!off.Keep(small1, forty) && !off.Read(small1, 100, got) && off.Count().files == 0 && off.MakeWorkFolder().empty(),
          "with no folder the cache is off");
    const std::wstring work = again.MakeWorkFolder();
    check(!work.empty() && Put(work + L"\\model.mdl") && Put(work + L"\\modelT.mdl"), "a work folder is made");
    RemoveWorkFolder(work);
    check(!Stands(work), "and removed with its two files");
}

void TestDeleteOwn(Checker& check, const std::wstring& root) {
    const std::wstring dir = root + L"\\own";
    const std::wstring kept = files::RelOf(Key{"gordon", 1, Kind::Large});
    const std::wstring bucket = dir + L"\\" + kept.substr(0, 2);
    const std::wstring dead = dir + L"\\work-" + std::to_wstring(kNoProcess) + L"-1";
    const std::wstring live = dir + L"\\work-" + std::to_wstring(::GetCurrentProcessId()) + L"-1";
    Cache cache(dir, kBound);
    check(cache.Keep(kept, "x") && cache.Keep(files::RelOf(ListFile::Models), "x"), "files are written");
    const std::wstring temp = dir + L"\\" + kept + L"." + std::to_wstring(kNoProcess) + L".tmp";
    const std::wstring strangers[] = {dir + L"\\readme.txt", bucket + L"\\notes.txt", dir + L"\\other\\61-1.s"};
    check(files::MakeFolder(dir + L"\\other") && Put(temp) && Put(strangers[0]) && Put(strangers[1]) && Put(strangers[2]) &&
              files::MakeFolder(dead) && Put(dead + L"\\model.mdl") && files::MakeFolder(live) && Put(live + L"\\model.mdl"),
          "temporaries, strangers' files and work folders are written");
    check(!files::DeleteOwnAt(dir), "a running process's work folder stays, and not all went");
    check(!Stands(dir + L"\\" + kept) && !Stands(dir + L"\\list.models") && !Stands(temp) && !Stands(dead),
          "the cache's files, a dead process's temporary and work folder are gone");
    check(Stands(live + L"\\model.mdl") && Stands(strangers[0]) && Stands(strangers[1]) && Stands(strangers[2]),
          "a running process's work folder and strangers' files stay");
    check(files::DeleteWork(live) && files::DeleteOwnAt(dir), "without it all went, whatever strangers keep");
    check(Stands(strangers[0]) && files::DeleteOwnAt(root + L"\\never-made"), "a folder that is not there is empty");
}

void TestLinks(Checker& check, const std::wstring& root) {
    const std::wstring kept = files::RelOf(Key{"gordon", 1, Kind::Small});
    const std::wstring target = root + L"\\linked", bucket = target + L"\\" + kept.substr(0, 2);
    const std::wstring inTarget = target + L"\\" + kept;
    check(files::MakeFolder(target) && files::MakeFolder(bucket) && Put(inTarget), "the folder a link would lead to");
    const std::wstring part = root + L"\\part", whole = root + L"\\whole";
    const std::wstring links[] = {part + L"\\" + kept.substr(0, 2), whole};
    if (!files::MakeFolder(part) || !MakeJunction(links[0], bucket)) {
        UE_LOGI("catalog_cache selftest: the link cases are skipped, this PC does not let a junction be made");
        return;
    }
    Cache inside(part, kBound);
    std::string got;
    check(!inside.Read(kept, 100, got) && !inside.Keep(kept, "y") && Stands(inTarget), "a linked folder is not used");
    check(!files::DeleteOwnAt(part) && Stands(inTarget), "DeleteOwn refuses a linked folder");
    if (MakeJunction(links[1], target)) {
        Cache over(whole, kBound);
        over.Clear();
        check(!over.Keep(kept, "y") && over.MakeWorkFolder().empty() && !files::DeleteOwnAt(whole) && Stands(inTarget),
              "nor a linked cache folder");
    }
    for (const std::wstring& link : links) ::RemoveDirectoryW(link.c_str());   // the junctions alone, before any removal
}

// ---- the scratch folder ----

void Remove(const std::wstring& dir) {
    std::error_code ec;
    fs::remove_all(fs::path(dir), ec);
}

// Scratch folders of runs that are gone are removed whole.
void SweepDead(const std::wstring& parent) {
    std::vector<files::Listed> entries;
    files::List(parent, entries);
    const std::wstring prefix = kScratchPrefix;
    for (const files::Listed& entry : entries) {
        if (!entry.folder || entry.link || entry.name.size() <= prefix.size() ||
            entry.name.compare(0, prefix.size(), prefix) != 0)
            continue;
        const unsigned long long pid = std::wcstoull(entry.name.c_str() + prefix.size(), nullptr, 10);
        if (pid != 0 && pid <= 0xFFFFFFFFull && !atomic_file::ProcessRunning(static_cast<unsigned long>(pid)))
            Remove(parent + L"\\" + entry.name);
    }
}

Checker Body() {
    Checker check;
    TestNames(check);
    TestPlan(check);
    const std::wstring data = files::LongPath(coop::data_place::DownloadedDir());
    if (data.empty()) {
        UE_LOGI("catalog_cache selftest: the disk cases are skipped, the mod has no data folder");
    } else {
        SweepDead(data);
        const std::wstring root = data + L"\\" + kScratchPrefix + std::to_wstring(::GetCurrentProcessId());
        Remove(root);
        if (files::MakeFolder(root) && Put(root + L"\\probe")) {
            TestCache(check, root);
            TestDeleteOwn(check, root);
            TestLinks(check, root);
        } else {
            UE_LOGI("catalog_cache selftest: the disk cases are skipped, the mod's data folder takes no write");
        }
        Remove(root);
    }
    if (check.pass != check.total) UE_LOGE("catalog_cache selftest FAIL: %d of %d checks passed", check.pass, check.total);
    else UE_LOGI("catalog_cache selftest: ALL PASS (%d checks)", check.total);
    return check;
}

}  // namespace

bool RunSelftest(int& passed, int& total) {
    static std::once_flag ran;
    static Checker verdict;
    std::call_once(ran, [] { verdict = Body(); });
    passed = verdict.pass;
    total = verdict.total;
    return passed == total;
}

}  // namespace coop::catalog_cache
