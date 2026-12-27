// coop/content_store/store.cpp -- see coop/content_store/store.h and content_store.h.
//
// The index and the state are written by the store's thread alone once it runs, so that thread reads them with no lock and
// chooses what goes with none; every other thread takes the mutex for a lookup or to queue a job. No disk step, hash or
// check runs under it.

#include "store.h"

#include "store_files.h"
#include "store_index.h"

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <condition_variable>
#include <cwchar>
#include <deque>
#include <exception>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_set>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>  // SetThreadPriority

namespace coop::content_store {
namespace {

constexpr const char* kNoProductRule = "the kind's check gave no product";

struct Job {
    enum class What : uint8_t { Scan, Trim, Clear, Empty, Read, Write };
    What                 what = What::Trim;
    uint64_t             ticket = 0;
    Id                   id{};
    uint32_t             bytes = 0;
    CheckFn              check;
    std::vector<uint8_t> data;
    std::wstring         folder;               // Empty: the other store's mod data folder
    void (*emptied)() = nullptr;               // Empty: said when none of its files is left
};

}  // namespace

class Store::Shared : public std::enable_shared_from_this<Store::Shared> {
public:
    Shared(bool saysLines, uint64_t waitingLimit) : says(saysLines), waitingMax(waitingLimit) {}

    void Start(const std::filesystem::path& modData, std::optional<uint64_t> bytes, HashFn hashOf);
    void SetBound(std::optional<uint64_t> bytes);
    bool Ready() const;
    bool Has(const Id& id, uint32_t bytes) const;
    void Read(uint64_t ticket, const Id& id, uint32_t bytes, CheckFn check);
    bool TakeDone(Done& out);
    void Keep(const Id& id, std::vector<uint8_t> bytes);
    void Clear();
    void Empty(const std::filesystem::path& modData, void (*emptied)());
    void AlsoEmpty(bool (*also)(const std::wstring&));
    Now Current() const;
    uint32_t Revision() const;
    void Stop();
    std::filesystem::path KeptFile(const Id& id) const;
    void DevBlind(bool on);
    void DevSkipHash(bool on);
    void Settle();

private:
    const bool     says;
    const uint64_t waitingMax;
    HashFn     hash = nullptr;   // set by Start, before the thread
    mutable std::mutex      mu;
    std::condition_variable wake, idle;

    // Under mu.
    std::deque<Job>         jobs;
    std::deque<Done>        done;
    Index                   index;               // written by the store's thread alone
    State                   state = State::Off;  // written by Start, then by the store's thread alone
    std::optional<uint64_t> bound;
    bool                    started = false;
    bool                    busy = false;
    size_t                  waitingBytes = 0;
    size_t                  writes = 0;
    uint32_t                dropped = 0;
    uint32_t                hashMisses = 0;
    uint32_t                revision = 0;
    bool (*alsoEmpty)(const std::wstring&) = nullptr;

    std::wstring      root;   // the content folder, set before the thread runs
    std::atomic<bool> stop{false}, blind{false}, skipHash{false};
    bool              saidNotKept = false;   // the store's thread
    std::unordered_set<Id, IdHash> damaged;  // the store's thread: found wrong on a read, and the delete failed

    std::wstring FolderPath(const Id& id) const { return root + L"\\" + files::FolderOf(id); }
    std::wstring FilePath(const Id& id) const { return FolderPath(id) + L"\\" + files::NameOf(id); }
    bool Zero() const { return bound && *bound == 0; }   // mu held, or the store's thread

    // mu held.
    void AnswerMiss(uint64_t ticket) { done.push_back(Done{ticket, Answer::Miss, {}}); }
    void DropWaiting(bool reads);
    void QueueNext(Job::What what);

    // The store's thread.
    void Run();
    void Do(Job& job);
    void TurnOff(const char* why);
    bool LinksClear(const std::wstring& folder);
    bool Delete(const Id& id);
    bool DropForRoom(const Id& id);
    void Scan();
    void Trim();
    void DeleteAll();
    void EmptyOther(const Job& job);
    Done ReadKept(const Job& job);
    void WriteKept(const Job& job);
    void NotKept(const char* why);
};

// The waiting writes go; with `reads`, the waiting reads are answered Miss too.
void Store::Shared::DropWaiting(bool reads) {
    for (auto it = jobs.begin(); it != jobs.end();) {
        if (it->what == Job::What::Write) {
            waitingBytes -= it->data.size();
            --writes;
        } else if (it->what == Job::What::Read && reads) {
            AnswerMiss(it->ticket);
        } else {
            ++it;
            continue;
        }
        it = jobs.erase(it);
    }
}

// Behind the job in hand, and behind a scan not begun: the scan runs whole before any other job.
void Store::Shared::QueueNext(Job::What what) {
    Job job;
    job.what = what;
    const bool scanFirst = !jobs.empty() && jobs.front().what == Job::What::Scan;
    jobs.insert(jobs.begin() + (scanFirst ? 1 : 0), std::move(job));
}

void Store::Shared::Run() {
    std::unique_lock<std::mutex> lk(mu);
    for (;;) {
        wake.wait(lk, [this] { return stop.load() || !jobs.empty(); });
        if (stop.load()) break;
        Job job = std::move(jobs.front());
        jobs.pop_front();
        busy = true;
        lk.unlock();
        const bool isWrite = job.what == Job::What::Write;
        const size_t held = job.data.size();
        Do(job);
        job = Job{};   // its bytes and its check go off the lock
        lk.lock();
        if (isWrite) {
            waitingBytes -= held;
            --writes;
        }
        busy = false;
        if (jobs.empty()) idle.notify_all();
    }
    busy = false;
    idle.notify_all();
}

// A job that throws ends as a Miss and deletes nothing, as bulk_worker wraps its own.
void Store::Shared::Do(Job& job) {
    Done answer{job.ticket, Answer::Miss, {}};
    const char* threw = nullptr;
    try {
        switch (job.what) {
        case Job::What::Scan:  Scan(); break;
        case Job::What::Trim:  Trim(); break;
        case Job::What::Clear: DeleteAll(); break;
        case Job::What::Empty: EmptyOther(job); break;
        case Job::What::Read:  answer = ReadKept(job); break;
        case Job::What::Write: WriteKept(job); break;
        }
    } catch (const std::bad_alloc&) {
        threw = "no memory";
    } catch (const std::exception&) {
        threw = "an exception";
    } catch (...) {
        threw = "an unknown exception";
    }
    if (threw && says) UE_LOGE("content_store: a job ended with %s", threw);
    if (threw && job.what == Job::What::Scan) TurnOff("the scan did not finish");
    if (job.what == Job::What::Read) {
        std::lock_guard<std::mutex> lk(mu);
        done.push_back(std::move(answer));
    }
}

void Store::Shared::TurnOff(const char* why) {
    Index gone;   // freed after the lock
    {
        std::lock_guard<std::mutex> lk(mu);
        state = State::Off;
        std::swap(index, gone);
        ++revision;
        DropWaiting(true);
    }
    if (says) UE_LOGW("content_store: %s -- no file is kept or read for the rest of this run", why);
}

// Asked at the scan and again before each write and delete: a link would carry them out of the mod's folder.
bool Store::Shared::LinksClear(const std::wstring& folder) {
    if (!files::IsLink(root) && !files::IsLink(folder)) return true;
    TurnOff("the content folder, or one inside it, is a link");
    return false;
}

// False when the file still stands.
bool Store::Shared::Delete(const Id& id) {
    if (!LinksClear(FolderPath(id))) return false;
    if (!files::Delete(FilePath(id)).ok()) return false;
    std::lock_guard<std::mutex> lk(mu);
    index.Remove(id);
    ++revision;
    return true;
}

// Deletes a file chosen to make room. One that cannot be deleted stays held and counted and is not chosen again in this run,
// so the choice after it takes the next oldest.
bool Store::Shared::DropForRoom(const Id& id) {
    if (Delete(id)) return true;
    if (state == State::Off) return false;
    {
        std::lock_guard<std::mutex> lk(mu);
        index.Stick(id);
    }
    if (says) UE_LOGW("content_store: a kept file cannot be deleted -- left where it is, the next oldest goes instead");
    return false;
}

// Folder by folder: each kept file's size and date, and the temporaries of processes that are gone are deleted.
void Store::Shared::Scan() {
    if (files::IsLink(root)) return TurnOff("the content folder is a link");
    Index found;
    std::vector<files::Listed> folders, entries;
    files::List(root, folders);
    for (const files::Listed& folder : folders) {
        if (!files::IsFolderName(folder.name)) continue;
        if (folder.link) return TurnOff("a folder inside the content folder is a link");
        if (!folder.folder) continue;
        const std::wstring path = root + L"\\" + folder.name;
        files::List(path, entries);
        for (const files::Listed& entry : entries) {
            if (!entry.plain) continue;
            Id id{};
            unsigned long pid = 0;
            if (files::ParseName(entry.name, id)) {
                // A file in another folder than its name says is one no read would find.
                if (::_wcsicmp(files::FolderOf(id).c_str(), folder.name.c_str()) == 0)
                    found.Put(id, entry.size, entry.date);
            } else if (files::ParseTempName(entry.name, pid) && !atomic_file::ProcessRunning(pid)) {
                if (!LinksClear(path)) return;
                files::Delete(path + L"\\" + entry.name);
            }
        }
        if (stop.load()) return;
    }
    {
        std::lock_guard<std::mutex> lk(mu);
        index = std::move(found);
    }
    Trim();
    if (state == State::Off) return;
    {
        std::lock_guard<std::mutex> lk(mu);
        state = State::On;
        ++revision;
    }
    if (says)
        UE_LOGI("content_store: %zu files, %llu bytes kept", index.Files(), static_cast<unsigned long long>(index.Bytes()));
}

void Store::Shared::Trim() {
    std::optional<uint64_t> limit;
    {
        std::lock_guard<std::mutex> lk(mu);
        limit = bound;
    }
    if (state == State::Off || !limit) return;
    if (*limit == 0) return DeleteAll();
    std::vector<Id> go;
    for (bool again = true; again;) {
        again = false;
        index.Over(*limit, go);
        for (const Id& id : go) {
            if (stop.load() || state == State::Off) return;
            if (!DropForRoom(id)) again = true;
        }
    }
}

// Every kept file and every temporary of one.
void Store::Shared::DeleteAll() {
    if (state == State::Off) return;
    std::vector<Id> standing;
    files::Result first;
    std::wstring firstPath;
    const files::Swept swept = files::DeleteOwn(root, stop, standing, first, firstPath);
    if (swept == files::Swept::Link) return TurnOff("the content folder, or one inside it, is a link");
    if (swept == files::Swept::Stopped) return;
    if (swept == files::Swept::Left && says)
        UE_LOGW("content_store: '%s' was not deleted (%s)", ue_wrap::log::Text(firstPath).c_str(),
                files::Describe(first).c_str());
    // What stays in the index is chosen off the lock (this thread alone writes it); the old one is freed after it.
    Index next;
    if (!standing.empty()) {
        const std::unordered_set<Id, IdHash> stays(standing.begin(), standing.end());
        std::vector<Id> all;
        index.All(all);
        next = index;
        for (const Id& id : all)
            if (stays.count(id) == 0) next.Remove(id);
    }
    std::lock_guard<std::mutex> lk(mu);
    std::swap(index, next);
    ++revision;
}

Done Store::Shared::ReadKept(const Job& job) {
    const Done miss{job.ticket, Answer::Miss, {}};
    {
        std::lock_guard<std::mutex> lk(mu);
        if (state != State::On || Zero() || blind.load()) return miss;
    }
    std::vector<uint8_t> bytes;
    files::Reader file;
    const files::ReadEnd end = file.Read(FilePath(job.id), job.bytes, bytes);
    if (end == files::ReadEnd::Failed) return miss;
    if (end != files::ReadEnd::Whole) {
        // The index follows what the disk showed, so that a download of the file is written again.
        std::lock_guard<std::mutex> lk(mu);
        if (end == files::ReadEnd::Gone) index.Remove(job.id);
        else index.Put(job.id, file.DiskBytes(), file.Date());
        ++revision;
        return miss;
    }
    if (!skipHash.load()) {
        Id digest{};
        if (!hash(bytes.data(), bytes.size(), digest.data())) return miss;
        if (digest != job.id) {
            file.Close();
            const bool deleted = Delete(job.id);
            if (says)
                UE_LOGW("content_store: a kept file does not hash to its name -- %s",
                        deleted ? "deleted" : "it could not be deleted and is no longer held");
            std::lock_guard<std::mutex> lk(mu);
            ++hashMisses;
            if (!deleted) {
                damaged.insert(job.id);
                index.Remove(job.id);
                ++revision;
            }
            return miss;
        }
    }
    Product made = job.check ? job.check(job.id, bytes.data(), bytes.size()) : Product{};
    if (made.refusal || !made.product)
        return Done{job.ticket, Answer::Refused, Product{nullptr, made.refusal ? made.refusal : kNoProductRule}};
    uint64_t date = file.Date();
    const uint64_t now = files::NowDate();
    if (now > date + files::kDay && file.SetDate(now)) date = now;
    {
        std::lock_guard<std::mutex> lk(mu);
        index.Put(job.id, bytes.size(), date);
        index.Use(job.id);
    }
    return Done{job.ticket, Answer::Product, std::move(made)};
}

void Store::Shared::NotKept(const char* why) {
    if (!says || saidNotKept) return;
    saidNotKept = true;
    UE_LOGW("content_store: a file was not kept (%s) -- said once", why);
}

void Store::Shared::WriteKept(const Job& job) {
    std::optional<uint64_t> limit;
    {
        std::lock_guard<std::mutex> lk(mu);
        limit = bound;
    }
    const uint64_t size = job.data.size();
    if (state != State::On || !limit || *limit == 0 || index.Holds(job.id, size)) return;
    const std::wstring folder = FolderPath(job.id), path = FilePath(job.id);
    files::Result r = files::MakeFolder(root);
    if (r.ok()) r = files::MakeFolder(folder);
    if (!r.ok()) return NotKept(files::Describe(r).c_str());
    if (!LinksClear(folder)) return;
    // A damaged file that could not be deleted goes before its place is filled, or nothing is kept there.
    if (damaged.count(job.id) != 0) {
        if (!files::Delete(path).ok()) return NotKept("a damaged file in its place cannot be deleted");
        damaged.erase(job.id);
    }
    uint64_t free = 0;
    if (!files::FreeBytes(folder, free).ok() || free < kDriveFloor) return NotKept("under 2 GB free on the drive");
    std::vector<Id> go;
    for (bool again = true; again;) {
        again = false;
        if (!index.RoomFor(job.id, size, *limit, go))
            return NotKept("the files used since the game started, and any that cannot be deleted, fill the bound");
        for (const Id& id : go) {
            if (DropForRoom(id)) continue;
            if (state != State::On) return;
            again = true;   // chosen again without it, before anything else goes
            break;
        }
    }
    if (!LinksClear(folder)) return;
    bool stands = false;
    r = files::WriteNew(path, job.data, stands);
    if (stands) {
        // The same size: kept already. Another: a file cut short, deleted and written once more.
        files::Listed there;
        if (files::Stat(path, there) && there.plain) {
            if (there.size == size) r = {};
            else if (files::Delete(path).ok()) r = files::WriteNew(path, job.data, stands);
        }
    }
    if (!r.ok()) return NotKept(files::Describe(r).c_str());
    std::lock_guard<std::mutex> lk(mu);
    index.Put(job.id, size, files::NowDate());
    index.Use(job.id);
    ++revision;
}

// Another folder's files, the download folder the player left. What does not go is asked again at the next start.
void Store::Shared::EmptyOther(const Job& job) {
    std::vector<Id> standing;
    files::Result first;
    std::wstring firstPath;
    const files::Swept swept = files::DeleteOwn(job.folder + L"\\content", stop, standing, first, firstPath);
    if (swept == files::Swept::All) {
        bool (*also)(const std::wstring&) = nullptr;
        {
            std::lock_guard<std::mutex> lk(mu);
            also = alsoEmpty;
        }
        if (!also || also(job.folder)) job.emptied();
        return;
    }
    if (swept == files::Swept::Left && says)
        UE_LOGW("content_store: '%s' was not deleted (%s)", ue_wrap::log::Text(firstPath).c_str(),
                files::Describe(first).c_str());
    if (swept == files::Swept::Link && says)
        UE_LOGW("content_store: the download folder left behind holds a link, so it is not emptied");
}

// ---- what the store is asked, from any thread ----

void Store::Shared::Start(const std::filesystem::path& modData, std::optional<uint64_t> bytes, HashFn hashOf) {
    bool noFolder = false;
    std::optional<std::string> noThread;
    {
        std::lock_guard<std::mutex> lk(mu);
        if (started || stop.load()) return;
        started = true;
        hash = hashOf;   // before the thread that reads it
        bound = bytes;
        ++revision;
        if (!modData.empty()) root = files::LongPath(modData / L"content");
        noFolder = root.empty();
        if (!noFolder) {
            Job scan;
            scan.what = Job::What::Scan;
            jobs.push_back(std::move(scan));
            state = State::Scanning;
            try {
                std::thread thread([self = shared_from_this()] { self->Run(); });
                ::SetThreadPriority(thread.native_handle(), THREAD_PRIORITY_BELOW_NORMAL);
                thread.detach();
            } catch (const std::system_error& e) {
                jobs.clear();
                state = State::Off;
                noThread = e.what();
            }
        }
    }
    if (!says) return;
    if (noFolder) UE_LOGI("content_store: no folder to keep files in");
    if (noThread) UE_LOGE("content_store: the thread did not start (%s) -- no file is kept", noThread->c_str());
}

void Store::Shared::SetBound(std::optional<uint64_t> bytes) {
    {
        std::lock_guard<std::mutex> lk(mu);
        if (bound == bytes) return;
        bound = bytes;
        ++revision;
        if (state == State::Off || stop.load()) return;
        QueueNext(Job::What::Trim);
    }
    wake.notify_one();
}

bool Store::Shared::Ready() const {
    std::lock_guard<std::mutex> lk(mu);
    return state != State::Scanning || stop.load();
}

bool Store::Shared::Has(const Id& id, uint32_t bytes) const {
    std::lock_guard<std::mutex> lk(mu);
    return state == State::On && !stop.load() && !Zero() && !blind.load() && index.Holds(id, bytes);
}

void Store::Shared::Read(uint64_t ticket, const Id& id, uint32_t bytes, CheckFn check) {
    {
        std::lock_guard<std::mutex> lk(mu);
        if (state == State::Off || stop.load() || Zero() || blind.load()) return AnswerMiss(ticket);
        Job job;
        job.what = Job::What::Read;
        job.ticket = ticket;
        job.id = id;
        job.bytes = bytes;
        job.check = std::move(check);
        jobs.push_back(std::move(job));
    }
    wake.notify_one();
}

bool Store::Shared::TakeDone(Done& out) {
    std::lock_guard<std::mutex> lk(mu);
    if (done.empty()) return false;
    out = std::move(done.front());
    done.pop_front();
    return true;
}

void Store::Shared::Keep(const Id& id, std::vector<uint8_t> bytes) {
    bool firstDrop = false;
    {
        std::lock_guard<std::mutex> lk(mu);
        if (state == State::Off || stop.load() || !bound || *bound == 0) return;
        if (waitingBytes + bytes.size() > waitingMax) {
            firstDrop = dropped++ == 0;
        } else {
            Job job;
            job.what = Job::What::Write;
            job.id = id;
            job.data = std::move(bytes);
            const size_t size = job.data.size();
            jobs.push_back(std::move(job));
            waitingBytes += size;
            ++writes;
        }
    }
    if (firstDrop && says) UE_LOGW("content_store: too much waits to be written -- not every file is kept");
    wake.notify_one();
}

void Store::Shared::Clear() {
    {
        std::lock_guard<std::mutex> lk(mu);
        if (state == State::Off || stop.load()) return;
        DropWaiting(true);
        QueueNext(Job::What::Clear);
    }
    wake.notify_one();
}

void Store::Shared::Empty(const std::filesystem::path& modData, void (*emptied)()) {
    Job job;
    job.what = Job::What::Empty;
    if (!modData.empty()) job.folder = files::LongPath(modData);
    job.emptied = emptied;
    if (job.folder.empty() || !emptied) return;
    {
        std::lock_guard<std::mutex> lk(mu);
        if (state == State::Off || stop.load()) return;
        jobs.push_back(std::move(job));
    }
    wake.notify_one();
}

void Store::Shared::AlsoEmpty(bool (*also)(const std::wstring&)) {
    std::lock_guard<std::mutex> lk(mu);
    alsoEmpty = also;
}

Now Store::Shared::Current() const {
    std::lock_guard<std::mutex> lk(mu);
    Now now;
    now.files = index.Files();
    now.bytes = index.Bytes();
    now.bound = bound;
    now.state = state;
    now.writes = writes;
    now.dropped = dropped;
    now.hashMisses = hashMisses;
    return now;
}

uint32_t Store::Shared::Revision() const {
    std::lock_guard<std::mutex> lk(mu);
    return revision;
}

void Store::Shared::Stop() {
    {
        std::lock_guard<std::mutex> lk(mu);
        if (stop.exchange(true)) return;
        DropWaiting(true);
        jobs.clear();
        ++revision;
    }
    wake.notify_all();
    idle.notify_all();
}

std::filesystem::path Store::Shared::KeptFile(const Id& id) const {
    std::lock_guard<std::mutex> lk(mu);
    if (state != State::On || !index.Has(id)) return {};
    return FilePath(id);
}

void Store::Shared::DevBlind(bool on) {
    std::lock_guard<std::mutex> lk(mu);
    blind.store(on);
    ++revision;
}

void Store::Shared::DevSkipHash(bool on) { skipHash.store(on); }

void Store::Shared::Settle() {
    std::unique_lock<std::mutex> lk(mu);
    idle.wait(lk, [this] { return jobs.empty() && !busy; });
}

// ---- the store itself: its thread may outlive it, so all it has is in Shared ----

Store::Store(bool says, uint64_t waitingMax) : s_(std::make_shared<Shared>(says, waitingMax)) {}
Store::~Store() { s_->Stop(); }

void Store::Start(const std::filesystem::path& modData, std::optional<uint64_t> bytes, HashFn hash) {
    s_->Start(modData, bytes, hash);
}
void Store::SetBound(std::optional<uint64_t> bytes) { s_->SetBound(bytes); }
bool Store::Ready() const { return s_->Ready(); }
bool Store::Has(const Id& id, uint32_t bytes) const { return s_->Has(id, bytes); }
void Store::Read(uint64_t ticket, const Id& id, uint32_t bytes, CheckFn check) {
    s_->Read(ticket, id, bytes, std::move(check));
}
bool Store::TakeDone(Done& out) { return s_->TakeDone(out); }
void Store::Keep(const Id& id, std::vector<uint8_t> bytes) { s_->Keep(id, std::move(bytes)); }
void Store::Clear() { s_->Clear(); }
void Store::Empty(const std::filesystem::path& modData, void (*emptied)()) { s_->Empty(modData, emptied); }
void Store::AlsoEmpty(bool (*also)(const std::wstring& modData)) { s_->AlsoEmpty(also); }
Now Store::Current() const { return s_->Current(); }
uint32_t Store::Revision() const { return s_->Revision(); }
void Store::Stop() { s_->Stop(); }
std::filesystem::path Store::KeptFile(const Id& id) const { return s_->KeptFile(id); }
void Store::DevBlind(bool on) { s_->DevBlind(on); }
void Store::DevSkipHash(bool on) { s_->DevSkipHash(on); }
void Store::Settle() { s_->Settle(); }

}  // namespace coop::content_store
