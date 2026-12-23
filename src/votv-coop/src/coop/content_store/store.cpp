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
    enum class What : uint8_t { Scan, Trim, Clear, Read, Write };
    What                 what = What::Trim;
    uint64_t             ticket = 0;
    Id                   id{};
    uint32_t             bytes = 0;
    CheckFn              check;
    std::vector<uint8_t> data;
};

}  // namespace

struct Store::Shared {
    Shared(bool saysLines, uint64_t waitingLimit) : says(saysLines), waitingMax(waitingLimit) {}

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

// Every kept file and every temporary of one, in the two-hex folders and nowhere else.
void Store::Shared::DeleteAll() {
    if (state == State::Off) return;
    if (files::IsLink(root)) return TurnOff("the content folder is a link");
    std::vector<Id> standing;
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
            const bool kept = files::ParseName(entry.name, id);
            if (!kept && !files::ParseTempName(entry.name, pid)) continue;
            if (stop.load() || !LinksClear(path)) return;
            if (!files::Delete(path + L"\\" + entry.name).ok() && kept) standing.push_back(id);
        }
    }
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

// ---- one store ----

Store::Store(bool says, uint64_t waitingMax) : s_(std::make_shared<Shared>(says, waitingMax)) {}

Store::~Store() { Stop(); }

void Store::Start(const std::filesystem::path& modData, std::optional<uint64_t> bytes, HashFn hash) {
    bool noFolder = false;
    std::optional<std::string> noThread;
    {
        std::lock_guard<std::mutex> lk(s_->mu);
        if (s_->started || s_->stop.load()) return;
        s_->started = true;
        s_->hash = hash;   // before the thread that reads it
        s_->bound = bytes;
        ++s_->revision;
        if (!modData.empty()) s_->root = files::LongPath(modData / L"content");
        noFolder = s_->root.empty();
        if (!noFolder) {
            Job scan;
            scan.what = Job::What::Scan;
            s_->jobs.push_back(std::move(scan));
            s_->state = State::Scanning;
            try {
                std::thread thread([shared = s_] { shared->Run(); });
                ::SetThreadPriority(thread.native_handle(), THREAD_PRIORITY_BELOW_NORMAL);
                thread.detach();
            } catch (const std::system_error& e) {
                s_->jobs.clear();
                s_->state = State::Off;
                noThread = e.what();
            }
        }
    }
    if (!s_->says) return;
    if (noFolder) UE_LOGI("content_store: no folder to keep files in");
    if (noThread) UE_LOGE("content_store: the thread did not start (%s) -- no file is kept", noThread->c_str());
}

void Store::SetBound(std::optional<uint64_t> bytes) {
    {
        std::lock_guard<std::mutex> lk(s_->mu);
        if (s_->bound == bytes) return;
        s_->bound = bytes;
        ++s_->revision;
        if (s_->state == State::Off || s_->stop.load()) return;
        s_->QueueNext(Job::What::Trim);
    }
    s_->wake.notify_one();
}

bool Store::Ready() const {
    std::lock_guard<std::mutex> lk(s_->mu);
    return s_->state != State::Scanning || s_->stop.load();
}

bool Store::Has(const Id& id, uint32_t bytes) const {
    std::lock_guard<std::mutex> lk(s_->mu);
    return s_->state == State::On && !s_->stop.load() && !s_->Zero() && !s_->blind.load() && s_->index.Holds(id, bytes);
}

void Store::Read(uint64_t ticket, const Id& id, uint32_t bytes, CheckFn check) {
    {
        std::lock_guard<std::mutex> lk(s_->mu);
        if (s_->state == State::Off || s_->stop.load() || s_->Zero() || s_->blind.load()) return s_->AnswerMiss(ticket);
        Job job;
        job.what = Job::What::Read;
        job.ticket = ticket;
        job.id = id;
        job.bytes = bytes;
        job.check = std::move(check);
        s_->jobs.push_back(std::move(job));
    }
    s_->wake.notify_one();
}

bool Store::TakeDone(Done& out) {
    std::lock_guard<std::mutex> lk(s_->mu);
    if (s_->done.empty()) return false;
    out = std::move(s_->done.front());
    s_->done.pop_front();
    return true;
}

void Store::Keep(const Id& id, std::vector<uint8_t> bytes) {
    bool firstDrop = false;
    {
        std::lock_guard<std::mutex> lk(s_->mu);
        if (s_->state == State::Off || s_->stop.load() || !s_->bound || *s_->bound == 0) return;
        if (s_->waitingBytes + bytes.size() > s_->waitingMax) {
            firstDrop = s_->dropped++ == 0;
        } else {
            Job job;
            job.what = Job::What::Write;
            job.id = id;
            job.data = std::move(bytes);
            const size_t size = job.data.size();
            s_->jobs.push_back(std::move(job));
            s_->waitingBytes += size;
            ++s_->writes;
        }
    }
    if (firstDrop && s_->says) UE_LOGW("content_store: too much waits to be written -- not every file is kept");
    s_->wake.notify_one();
}

void Store::Clear() {
    {
        std::lock_guard<std::mutex> lk(s_->mu);
        if (s_->state == State::Off || s_->stop.load()) return;
        s_->DropWaiting(true);
        s_->QueueNext(Job::What::Clear);
    }
    s_->wake.notify_one();
}

Now Store::Current() const {
    std::lock_guard<std::mutex> lk(s_->mu);
    Now now;
    now.files = s_->index.Files();
    now.bytes = s_->index.Bytes();
    now.bound = s_->bound;
    now.state = s_->state;
    now.writes = s_->writes;
    now.dropped = s_->dropped;
    now.hashMisses = s_->hashMisses;
    return now;
}

uint32_t Store::Revision() const {
    std::lock_guard<std::mutex> lk(s_->mu);
    return s_->revision;
}

void Store::Stop() {
    {
        std::lock_guard<std::mutex> lk(s_->mu);
        if (s_->stop.exchange(true)) return;
        s_->DropWaiting(true);
        s_->jobs.clear();
        ++s_->revision;
    }
    s_->wake.notify_all();
    s_->idle.notify_all();
}

std::filesystem::path Store::KeptFile(const Id& id) const {
    std::lock_guard<std::mutex> lk(s_->mu);
    if (s_->state != State::On || !s_->index.Has(id)) return {};
    return s_->FilePath(id);
}

void Store::DevBlind(bool on) {
    std::lock_guard<std::mutex> lk(s_->mu);
    s_->blind.store(on);
    ++s_->revision;
}

void Store::DevSkipHash(bool on) { s_->skipHash.store(on); }

void Store::Settle() {
    std::unique_lock<std::mutex> lk(s_->mu);
    s_->idle.wait(lk, [this] { return s_->jobs.empty() && !s_->busy; });
}

}  // namespace coop::content_store
