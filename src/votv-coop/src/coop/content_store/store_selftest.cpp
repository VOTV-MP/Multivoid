// coop/content_store/store_selftest.cpp -- the boot selftest of the store, on stores of its own in a scratch folder of this
// process: the bound, what deletes a file and what does not, a link, Clear, leftovers, a folder left behind, the
// line of waiting writes, a long path, and one Done for every ticket. What this PC does not let be set up is
// skipped with a line, never a FAIL.

#include "store.h"

#include "store_files.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/mod_data/data_place.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>

#include <atomic>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>

namespace coop::content_store {
namespace {

namespace fs = std::filesystem;

constexpr const wchar_t* kScratchPrefix = L"multivoid.selftest-store.";
constexpr uint64_t kRow = 64u << 10;                  // what a tiny file counts against the bound
constexpr uint64_t kWide = 1ull << 30;                // a bound nothing here fills
constexpr uint64_t kSmallWaiting = 64u << 10;         // the queue case's limit of waiting writes, so it holds no 32 MB
constexpr unsigned long kNoProcess = 0xFFFFFFF0ul;    // no process has this id
// How long a held read may take to start before its case is left unjudged (INVALID, not FAIL: a loaded PC or an antivirus
// can delay a file's open). There are two holds, so 2 s in all at the worst.
constexpr DWORD kHoldWaitMs = 1000;

HashFn g_hash = nullptr;   // RunSelftest's, for the made-up files and the stores of this file

struct Checker {
    int pass = 0;
    int total = 0;
    int unjudged = 0;   // cases left out because what they wait for did not come in time
    void Invalid(const char* what) {
        ++unjudged;
        UE_LOGW("content_store selftest: INVALID, %s", what);
    }
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        UE_LOGE("content_store selftest FAIL: %s", what);
    }
};

struct File {
    std::vector<uint8_t> bytes;
    Id                   id{};
    uint32_t Size() const { return static_cast<uint32_t>(bytes.size()); }
};

File Make(uint8_t n, size_t size = 10) {
    File file;
    file.bytes.assign(size, n);
    g_hash(file.bytes.data(), file.bytes.size(), file.id.data());
    return file;
}

// ---- the disk, by hand ----

std::wstring KeptAt(const std::wstring& dir, const Id& id) {
    return dir + L"\\content\\" + files::FolderOf(id) + L"\\" + files::NameOf(id);
}

bool Stands(const std::wstring& path) {
    files::Listed entry;
    return files::Stat(path, entry);
}

uint64_t SizeAt(const std::wstring& path) {
    files::Listed entry;
    return files::Stat(path, entry) ? entry.size : 0;
}

// A file written by hand, last written `daysAgo`.
bool Put(const std::wstring& path, const std::vector<uint8_t>& bytes, unsigned daysAgo = 0) {
    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote, nullptr) && wrote == bytes.size();
    const uint64_t date = files::NowDate() - daysAgo * files::kDay;
    const FILETIME time{static_cast<DWORD>(date), static_cast<DWORD>(date >> 32)};
    ok = ::SetFileTime(h, nullptr, nullptr, &time) && ok;
    ::CloseHandle(h);
    return ok;
}

bool MakeFolders(const std::wstring& dir, const Id& id) {
    const std::wstring content = dir + L"\\content";
    return files::MakeFolder(dir).ok() && files::MakeFolder(content).ok() &&
           files::MakeFolder(content + L"\\" + files::FolderOf(id)).ok();
}

// `bytes` as the kept file of `id` under `dir`.
bool Place(const std::wstring& dir, const Id& id, const std::vector<uint8_t>& bytes, unsigned daysAgo = 0) {
    return MakeFolders(dir, id) && Put(KeptAt(dir, id), bytes, daysAgo);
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

// ---- reading ----

CheckFn Accept() {
    return [](const Id&, const uint8_t*, size_t) { return Product{std::make_shared<int>(1), nullptr}; };
}

std::vector<Done> Drain(Store& store) {
    store.Settle();
    std::vector<Done> out;
    for (Done done; store.TakeDone(done);) out.push_back(std::move(done));
    return out;
}

int Answers(const std::vector<Done>& done, uint64_t ticket, Answer answer) {
    int n = 0, any = 0;
    for (const Done& d : done) {
        any += d.ticket == ticket;
        n += d.ticket == ticket && d.answer == answer;
    }
    return any == 1 ? n : 0;
}

// Whether the read got exactly one Done, and it was `answer`.
bool Reads(Store& store, uint64_t ticket, const Id& id, uint32_t bytes, Answer answer, CheckFn check = Accept()) {
    store.Read(ticket, id, bytes, std::move(check));
    return Answers(Drain(store), ticket, answer) == 1;
}

// A read whose check holds the store's thread until Release. The events live as long as the check does: a read that starts
// after the case has gone still finds them.
struct Hold {
    struct Events {
        HANDLE entered = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE release = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ~Events() {
            ::CloseHandle(entered);
            ::CloseHandle(release);
        }
    };
    std::shared_ptr<Events> events = std::make_shared<Events>();
    ~Hold() { Release(); }
    // False: the read had not started within kHoldWaitMs.
    bool Start(Store& store, uint64_t ticket, const File& file) {
        store.Read(ticket, file.id, file.Size(), [held = events](const Id&, const uint8_t*, size_t) {
            ::SetEvent(held->entered);
            ::WaitForSingleObject(held->release, INFINITE);
            return Product{std::make_shared<int>(1), nullptr};
        });
        return ::WaitForSingleObject(events->entered, kHoldWaitMs) == WAIT_OBJECT_0;
    }
    void Release() { ::SetEvent(events->release); }
};

// ---- the cases ----

void TestBound(Checker& check, const std::wstring& root) {
    const std::wstring dir = root + L"\\bound";
    const File a = Make(1), b = Make(2), c = Make(3), d = Make(4), e = Make(5);
    check(Place(dir, a.id, a.bytes, 30) && Place(dir, b.id, b.bytes, 20) && Place(dir, c.id, c.bytes, 10),
          "the files to be indexed are written");
    {
        Store s(false);
        s.Start(dir, 3 * kRow, g_hash);
        s.Settle();
        check(s.Ready() && s.Current().files == 3 && s.Has(a.id, 10) && s.Has(b.id, 10) && !s.Has(b.id, 11),
              "the scan indexes the kept files by id and size");
        check(Reads(s, 1, a.id, a.Size(), Answer::Product), "a kept file is read");
        s.Keep(d.id, d.bytes);
        s.Settle();
        check(s.Has(d.id, 10) && s.Has(a.id, 10) && !s.Has(b.id, 10) && s.Has(c.id, 10) && !Stands(KeptAt(dir, b.id)),
              "a tiny file counts as 64 KB, and a new one pushes out the oldest not used");
        s.Keep(d.id, d.bytes);
        s.Settle();
        check(s.Current().files == 3, "a file already kept pushes nothing out");
        s.SetBound(kRow);
        s.Settle();
        check(s.Current().files == 1 && s.Has(d.id, 10) && !Stands(KeptAt(dir, a.id)),
              "a smaller bound takes used files too, the oldest first");
        s.Keep(e.id, e.bytes);
        s.Settle();
        check(!s.Has(e.id, 10) && s.Has(d.id, 10), "where files used since the game started fill the bound, a new one is not kept");
        s.SetBound(0);
        s.Settle();
        check(s.Current().files == 0 && !s.Has(d.id, 10) && !Stands(KeptAt(dir, d.id)), "a bound of 0 deletes every file");
        check(Reads(s, 2, d.id, d.Size(), Answer::Miss), "a read at 0 gets one Miss");
        s.Keep(e.id, e.bytes);
        s.Settle();
        check(!Stands(KeptAt(dir, e.id)), "nothing is written at 0");
    }
    check(Place(dir, a.id, a.bytes, 30) && Place(dir, b.id, b.bytes, 20), "two more files are written");
    {
        Store s(false);
        s.Start(dir, std::nullopt, g_hash);
        s.Keep(c.id, c.bytes);
        s.Settle();
        check(s.Current().files == 2 && s.Has(a.id, 10) && !Stands(KeptAt(dir, c.id)) && Reads(s, 3, a.id, a.Size(), Answer::Product),
              "with no bound the store reads, writes nothing and trims nothing");
    }
    Store s(false);
    s.Start(dir, kRow, g_hash);
    s.Settle();
    check(s.Current().files == 1 && s.Has(a.id, 10) && !Stands(KeptAt(dir, b.id)), "the end of the scan trims to the bound");
}

void TestUndeletable(Checker& check, const std::wstring& root) {
    const std::wstring dir = root + L"\\undeletable";
    const File a = Make(6), b = Make(7), c = Make(8), d = Make(9);
    check(Place(dir, a.id, a.bytes, 30) && Place(dir, b.id, b.bytes, 20) && Place(dir, c.id, c.bytes, 10) &&
              ::SetFileAttributesW(KeptAt(dir, a.id).c_str(), FILE_ATTRIBUTE_READONLY),
          "files with the oldest read-only are written");
    Store s(false);
    s.Start(dir, 3 * kRow, g_hash);
    s.Settle();
    s.Keep(d.id, d.bytes);
    s.Settle();
    check(s.Has(d.id, 10) && s.Has(a.id, 10) && !s.Has(b.id, 10) && s.Has(c.id, 10),
          "a new file takes the next oldest where the oldest cannot be deleted");
    s.SetBound(2 * kRow);
    s.Settle();
    check(s.Current().files == 2 && s.Has(a.id, 10) && !s.Has(c.id, 10) && s.Has(d.id, 10) && !Stands(KeptAt(dir, c.id)),
          "and a smaller bound does too, the one that stands still counted");
    ::SetFileAttributesW(KeptAt(dir, a.id).c_str(), FILE_ATTRIBUTE_NORMAL);
}

void TestWhatDeletes(Checker& check, const std::wstring& root) {
    const std::wstring dir = root + L"\\reads";
    const File wrong = Make(10), other = Make(11), cut = Make(12, 1000), good = Make(13), thrown = Make(14), stuck = Make(16);
    const std::vector<uint8_t> half(cut.bytes.begin(), cut.bytes.begin() + 500);
    check(Place(dir, wrong.id, other.bytes) && Place(dir, cut.id, half) && Place(dir, good.id, good.bytes) &&
              Place(dir, thrown.id, thrown.bytes) && Place(dir, stuck.id, other.bytes) &&
              ::SetFileAttributesW(KeptAt(dir, stuck.id).c_str(), FILE_ATTRIBUTE_READONLY),
          "the files to be read are written");
    Store s(false);
    s.Start(dir, kWide, g_hash);
    s.Settle();
    check(s.Has(wrong.id, 10) && Reads(s, 1, wrong.id, 10, Answer::Miss) && !Stands(KeptAt(dir, wrong.id)) && !s.Has(wrong.id, 10),
          "a wrong hash of a whole file deletes it");
    check(!s.Has(cut.id, cut.Size()) && Reads(s, 2, cut.id, cut.Size(), Answer::Miss) && SizeAt(KeptAt(dir, cut.id)) == 500,
          "a file of another size is a Miss that deletes nothing");
    s.Keep(cut.id, cut.bytes);
    s.Settle();
    check(s.Has(cut.id, cut.Size()) && SizeAt(KeptAt(dir, cut.id)) == 1000 && Reads(s, 3, cut.id, cut.Size(), Answer::Product),
          "and Keep then writes it anew");

    s.Read(4, good.id, good.Size(), [](const Id&, const uint8_t*, size_t) { return Product{nullptr, "the made-up rule"}; });
    const std::vector<Done> refused = Drain(s);
    check(Answers(refused, 4, Answer::Refused) == 1 && std::strcmp(refused[0].product.refusal, "the made-up rule") == 0 &&
              Stands(KeptAt(dir, good.id)),
          "a refusal keeps the file and says its rule");
    check(Reads(s, 5, thrown.id, thrown.Size(), Answer::Miss,
                [](const Id&, const uint8_t*, size_t) -> Product { throw std::runtime_error("made up"); }) &&
              Stands(KeptAt(dir, thrown.id)),
          "a check that throws is a Miss that deletes nothing");

    check(Reads(s, 8, stuck.id, 10, Answer::Miss) && Stands(KeptAt(dir, stuck.id)) && !s.Has(stuck.id, 10),
          "a damaged file that cannot be deleted is no longer held");
    s.Keep(stuck.id, stuck.bytes);
    s.Settle();
    check(!s.Has(stuck.id, 10), "and while it stands nothing is taken for kept in its place");
    ::SetFileAttributesW(KeptAt(dir, stuck.id).c_str(), FILE_ATTRIBUTE_NORMAL);
    s.Keep(stuck.id, stuck.bytes);
    s.Settle();
    check(s.Has(stuck.id, 10) && Reads(s, 9, stuck.id, 10, Answer::Product), "once it can be deleted it is replaced");
    check(s.Current().hashMisses == 2, "each read of a file that did not hash is counted");

    s.DevBlind(true);
    check(!s.Has(good.id, 10) && !s.KeptFile(good.id).empty() && Reads(s, 6, good.id, 10, Answer::Miss),
          "with the blind red the store holds nothing, and still names its files");
    s.DevBlind(false);
    check(Place(dir, wrong.id, other.bytes), "a damaged file is written");
    s.DevSkipHash(true);
    check(Reads(s, 7, wrong.id, 10, Answer::Product) && Stands(KeptAt(dir, wrong.id)),
          "with the hash red a damaged file reaches the check");

    // A second copy of the game keeps what this one then finds standing.
    Store second(false);
    second.Start(dir, kWide, g_hash);
    second.Settle();
    const File late = Make(15);
    s.Keep(late.id, late.bytes);
    s.Settle();
    second.Keep(late.id, late.bytes);
    second.Settle();
    check(second.Has(late.id, late.Size()) && SizeAt(KeptAt(dir, late.id)) == late.Size(),
          "a file another store wrote is kept, not written twice");
}

void TestClear(Checker& check, const std::wstring& root) {
    const std::wstring dir = root + L"\\clear";
    const File a = Make(20), held = Make(21);
    check(Place(dir, a.id, a.bytes) && Place(dir, held.id, held.bytes) &&
              ::SetFileAttributesW(KeptAt(dir, held.id).c_str(), FILE_ATTRIBUTE_READONLY),
          "the files to clear are written");
    const std::wstring folder = dir + L"\\content\\" + files::FolderOf(a.id);
    const std::wstring named = folder + L"\\" + files::NameOf(a.id);
    const std::wstring dead = named + L"." + std::to_wstring(kNoProcess) + L".tmp";
    const std::wstring own = named + L"." + std::to_wstring(::GetCurrentProcessId()) + L".tmp";
    const std::wstring foreign = folder + L"\\note.txt", shortTemp = folder + L"\\x.123.tmp";
    const std::wstring above = dir + L"\\content\\" + files::NameOf(a.id);
    check(!atomic_file::ProcessRunning(kNoProcess), "the made-up process is not running");
    check(Put(dead, a.bytes) && Put(own, a.bytes) && Put(foreign, a.bytes) && Put(shortTemp, a.bytes),
          "the leftovers and the foreign files are written");
    Store s(false);
    s.Start(dir, kWide, g_hash);
    s.Settle();
    check(!Stands(dead) && Stands(own) && Stands(foreign) && Stands(shortTemp),
          "the scan takes a gone process's leftover and no other file");
    check(Put(dead, a.bytes) && Put(above, a.bytes), "files to leave and to take are written");
    s.Clear();
    s.Settle();
    check(!Stands(named) && !Stands(dead) && !Stands(own) && !s.Has(a.id, 10),
          "Clear deletes every kept file and temporary");
    check(s.Current().files == 1 && s.Has(held.id, 10) && Stands(KeptAt(dir, held.id)),
          "and the index keeps only what could not be deleted");
    ::SetFileAttributesW(KeptAt(dir, held.id).c_str(), FILE_ATTRIBUTE_NORMAL);
    check(Stands(foreign) && Stands(shortTemp) && Stands(above), "Clear leaves foreign files, and what is in no two-hex folder");
}

std::atomic<int> g_emptied{0};
void Emptied() { ++g_emptied; }
std::atomic<bool> g_alsoGone{false};   // what else the folder left behind holds: gone, or not
bool AlsoGone(const std::wstring&) { return g_alsoGone; }

// The download folder the player left: the store's own files under it go, and it says so only when none is left.
void TestEmptyOther(Checker& check, const std::wstring& root) {
    const std::wstring dir = root + L"\\now", left = root + L"\\left";
    const File a = Make(24), b = Make(25);
    check(Place(dir, a.id, a.bytes) && Place(left, a.id, a.bytes) && Place(left, b.id, b.bytes) &&
              ::SetFileAttributesW(KeptAt(left, b.id).c_str(), FILE_ATTRIBUTE_READONLY),
          "the two stores are written");
    const std::wstring foreign = left + L"\\content\\" + files::FolderOf(a.id) + L"\\note.txt";
    check(Put(foreign, a.bytes), "a file that is not the store's is written");
    g_emptied = 0;
    Store s(false);
    s.Start(dir, kWide, g_hash);
    s.Empty(left, &Emptied);
    s.Settle();
    check(!Stands(KeptAt(left, a.id)) && Stands(KeptAt(left, b.id)) && g_emptied == 0,
          "while one file does not go, the folder is not said to be empty");
    check(::SetFileAttributesW(KeptAt(left, b.id).c_str(), FILE_ATTRIBUTE_NORMAL) != 0, "the file is freed");
    s.AlsoEmpty(&AlsoGone);
    g_alsoGone = false;
    s.Empty(left, &Emptied);
    s.Settle();
    check(!Stands(KeptAt(left, b.id)) && g_emptied == 0, "while something else of the mod stays there, it is not said either");
    g_alsoGone = true;
    s.Empty(left, &Emptied);
    s.Settle();
    check(!Stands(KeptAt(left, b.id)) && Stands(foreign) && g_emptied == 1,
          "the folder left behind loses the store's files alone, and says so once");
    check(Stands(KeptAt(dir, a.id)) && s.Has(a.id, 10), "the store's own folder keeps its files");
}

void TestLinks(Checker& check, const std::wstring& root) {
    const File a = Make(30), b = Make(31);
    const std::wstring target = root + L"\\linked";
    check(files::MakeFolder(target).ok() && files::MakeFolder(target + L"\\" + files::FolderOf(a.id)).ok() &&
              Put(target + L"\\" + files::FolderOf(a.id) + L"\\" + files::NameOf(a.id), a.bytes),
          "the folder a link would lead to is written");
    const std::wstring inTarget = target + L"\\" + files::FolderOf(a.id) + L"\\" + files::NameOf(a.id);
    const std::wstring whole = root + L"\\link-content", part = root + L"\\link-folder", late = root + L"\\link-late";
    std::vector<std::wstring> links = {whole + L"\\content", part + L"\\content\\" + files::FolderOf(a.id)};
    if (!files::MakeFolder(whole).ok() || !MakeJunction(links[0], target)) {
        UE_LOGI("content_store selftest: the link cases are skipped, this PC does not let a junction be made");
        return;
    }
    {
        Store s(false);
        s.Start(whole, kWide, g_hash);
        s.Settle();
        s.Keep(b.id, b.bytes);
        check(s.Current().state == State::Off && !s.Has(a.id, 10) && Reads(s, 1, a.id, 10, Answer::Miss) && Stands(inTarget),
              "a link as the content folder turns the store off");
    }
    check(files::MakeFolder(part).ok() && files::MakeFolder(part + L"\\content").ok() &&
              MakeJunction(links[1], target + L"\\" + files::FolderOf(a.id)),
          "a link is made as a two-hex folder");
    {
        Store s(false);
        s.Start(part, kWide, g_hash);
        s.Settle();
        s.SetBound(0);
        s.Settle();
        check(s.Current().state == State::Off && Stands(inTarget), "a link as a two-hex folder turns the store off, and nothing goes");
    }
    Store s(false);
    check(files::MakeFolder(late).ok() && files::MakeFolder(late + L"\\content").ok(), "an empty store folder is made");
    s.Start(late, kWide, g_hash);
    s.Settle();
    links.push_back(late + L"\\content\\" + files::FolderOf(b.id));
    check(MakeJunction(links[2], target), "a link appears after the scan");
    s.Keep(b.id, b.bytes);
    s.Settle();
    check(s.Current().state == State::Off && !Stands(target + L"\\" + files::NameOf(b.id)),
          "a link met before a write turns the store off and nothing is written through it");
    for (const std::wstring& link : links) ::RemoveDirectoryW(link.c_str());
}

void TestLongPath(Checker& check, const std::wstring& root) {
    std::wstring dir = root;
    bool made = true;
    for (const wchar_t letter : {L'a', L'b', L'c'}) {
        dir += L"\\" + std::wstring(110, letter);
        made = made && files::MakeFolder(dir).ok();
    }
    if (!made) {
        UE_LOGI("content_store selftest: the long path case is skipped, this drive does not take one");
        return;
    }
    const File a = Make(40);
    Store s(false);
    s.Start(dir, kWide, g_hash);
    s.Keep(a.id, a.bytes);
    s.Settle();
    check(s.KeptFile(a.id).native().size() > 300 && s.Has(a.id, 10) && Reads(s, 1, a.id, 10, Answer::Product),
          "a file is kept and read under a path past 300 characters");
}

void TestQueueAndTickets(Checker& check, const std::wstring& root) {
    const std::wstring dir = root + L"\\queue";
    const File a = Make(50);
    check(Place(dir, a.id, a.bytes), "a file to hold the thread on is written");
    {
        Store s(false, kSmallWaiting);
        s.Start(dir, kWide, g_hash);
        s.Settle();
        Hold hold;
        if (!hold.Start(s, 10, a)) return check.Invalid("the read that was to hold the thread did not start in time");
        const File big = Make(51, kSmallWaiting / 2), over = Make(52, 1);
        s.Keep(big.id, big.bytes);
        s.Keep(a.id, big.bytes);
        check(s.Current().writes == 2 && s.Current().dropped == 0, "writes up to the limit may wait");
        s.Keep(over.id, over.bytes);
        check(s.Current().writes == 2 && s.Current().dropped == 1, "past the limit a file is dropped");
        for (uint64_t ticket = 11; ticket <= 13; ++ticket) s.Read(ticket, a.id, a.Size(), Accept());
        s.Clear();
        check(s.Current().writes == 0, "Clear drops the waiting writes");
        hold.Release();
        const std::vector<Done> done = Drain(s);
        check(done.size() == 4 && Answers(done, 10, Answer::Product) == 1 && Answers(done, 11, Answer::Miss) == 1 &&
                  Answers(done, 12, Answer::Miss) == 1 && Answers(done, 13, Answer::Miss) == 1,
              "Clear answers each waiting read once, and the one in hand ends");
        check(!Stands(KeptAt(dir, a.id)) && !Stands(KeptAt(dir, big.id)), "and nothing waiting was written");
    }
    check(Place(dir, a.id, a.bytes), "the file is written again");
    Store s(false);
    s.Start(dir, kWide, g_hash);
    s.Settle();
    Hold hold;
    if (!hold.Start(s, 20, a)) return check.Invalid("the second held read did not start in time");
    s.Read(21, a.id, a.Size(), Accept());
    s.Read(22, a.id, a.Size(), Accept());
    s.Stop();
    hold.Release();
    const std::vector<Done> done = Drain(s);
    check(done.size() == 3 && Answers(done, 20, Answer::Product) == 1 && Answers(done, 21, Answer::Miss) == 1 &&
              Answers(done, 22, Answer::Miss) == 1,
          "Stop answers each waiting read once");
    check(Reads(s, 23, a.id, a.Size(), Answer::Miss) && !s.Has(a.id, a.Size()), "a stopped store answers Miss");
}

void TestOff(Checker& check) {
    const File a = Make(60);
    Store never(false), empty(false);
    empty.Start(fs::path(), kWide, g_hash);
    check(never.Ready() && !never.Has(a.id, 10) && Reads(never, 1, a.id, 10, Answer::Miss),
          "a store not started answers Miss");
    empty.Keep(a.id, a.bytes);
    empty.Clear();
    check(empty.Ready() && empty.Current().state == State::Off && empty.Current().writes == 0 && Reads(empty, 2, a.id, 10, Answer::Miss),
          "with no folder the store is off");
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
        if (!entry.folder || entry.name.size() <= prefix.size() || entry.name.compare(0, prefix.size(), prefix) != 0) continue;
        const unsigned long long pid = std::wcstoull(entry.name.c_str() + prefix.size(), nullptr, 10);
        if (pid != 0 && pid <= 0xFFFFFFFFull && !atomic_file::ProcessRunning(static_cast<unsigned long>(pid)))
            Remove(parent + L"\\" + entry.name);
    }
}

bool Body() {
    Checker check;
    TestOff(check);
    const std::wstring data = files::LongPath(coop::data_place::DownloadedDir());
    uint64_t free = 0;
    if (data.empty()) {
        UE_LOGI("content_store selftest: the disk cases are skipped, the mod has no data folder");
    } else if (!files::FreeBytes(data, free).ok() || free < kDriveFloor + kWaitingMax) {
        UE_LOGI("content_store selftest: the disk cases are skipped, under 2 GB free nothing is written");
    } else {
        SweepDead(data);
        const std::wstring root = data + L"\\" + kScratchPrefix + std::to_wstring(::GetCurrentProcessId());
        Remove(root);
        if (files::MakeFolder(root).ok() && Put(root + L"\\probe", std::vector<uint8_t>(1))) {
            TestBound(check, root);
            TestUndeletable(check, root);
            TestWhatDeletes(check, root);
            TestClear(check, root);
            TestEmptyOther(check, root);
            TestLinks(check, root);
            TestLongPath(check, root);
            TestQueueAndTickets(check, root);
        } else {
            UE_LOGI("content_store selftest: the disk cases are skipped, the mod's data folder takes no write");
        }
        Remove(root);
    }
    if (check.pass != check.total) {
        UE_LOGE("content_store selftest FAIL: %d of %d checks passed", check.pass, check.total);
        return false;
    }
    if (check.unjudged != 0) {
        UE_LOGW("content_store selftest: INVALID, %d checks passed and %d cases were not judged", check.pass, check.unjudged);
        return false;
    }
    UE_LOGI("content_store selftest: ALL PASS (%d checks)", check.total);
    return true;
}

}  // namespace

bool RunSelftest(HashFn hash) {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [hash] {
        g_hash = hash;
        verdict = Body();
    });
    return verdict;
}

}  // namespace coop::content_store
