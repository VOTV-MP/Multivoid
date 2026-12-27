// coop/skin_file/skin_library.cpp -- see coop/skin_file/skin_library.h.

#include "coop/skin_file/skin_library.h"

#include "coop/dev/skin_import_red.h"
#include "coop/mod_data/data_place.h"
#include "coop/net/sha256.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_file.h"
#include "coop/skin_file/skin_worker.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <utility>

namespace coop::skin_file::library {
namespace {

namespace fs = std::filesystem;

struct Record {
    std::wstring leaf;
    fs::path path;
    uintmax_t size = 0;
    fs::file_time_type time{};
    std::string name;     // "" until hashed, and for a file that cannot be read or is too large
    std::string title;
    bool adult = false;
    State state = State::Checking;
    std::array<uint8_t, 32> id{};  // Ready only
    uint32_t bytes = 0;            // Ready only
    bool listed = false;
    bool unjudged = false;  // its refusal judges nothing (the read or the check failed): the next walk reads it again
    Refusal why = Refusal::None;
    Unread unread = Unread::No;
};

constexpr size_t kSubscribers = 8;

struct Store {
    std::mutex mu;
    std::vector<Record> files;    // every skin file of the folder, by name
    std::string pick;
    std::string walked;           // the pick of the walk whose files stand above
    size_t checking = 0;          // the running walk's check jobs not done
    bool walking = false, again = false;
    std::array<NewsFn, kSubscribers> subscribers{};
    size_t subscribed = 0;
    std::atomic<bool> viewPosted{false};  // a View is on its way to the game thread
};

// Never destroyed: the worker's thread may still be in a job when the process's statics go.
Store& Shared() {
    static Store* const store = new Store;
    return *store;
}

// Game thread.
void Tell(News news) {
    Store& s = Shared();
    std::array<NewsFn, kSubscribers> subscribers{};
    size_t n = 0;
    {
        std::lock_guard<std::mutex> lk(s.mu);
        subscribers = s.subscribers;
        n = s.subscribed;
    }
    for (size_t i = 0; i < n; ++i) subscribers[i](news);
}

// What Entries or More answers has changed: one View is posted until it has run.
void PostView(Store& s) {
    if (coop::dev::skin_import_red::Is(coop::dev::skin_import_red::Arm::NoNews)) return;  // [dev]
    if (s.viewPosted.exchange(true)) return;
    ue_wrap::game_thread::Post([] {
        Shared().viewPosted.store(false);  // a change from here on posts the next
        Tell(News::View);
    });
}

Entry EntryOf(const Record& r) {
    return {r.name, coop::text::ToUtf8(r.leaf), r.title, r.adult, r.state, r.id, r.bytes, r.why, r.unread};
}

std::vector<Entry> ViewOf(const std::vector<Record>& files) {
    std::vector<Entry> out;
    std::set<std::string> seen;
    for (const Record& r : files) {
        if (!r.listed || (!r.name.empty() && !seen.insert(r.name).second)) continue;
        out.push_back(EntryOf(r));
    }
    return out;
}

bool Beyond(const std::vector<Record>& files) {
    return std::any_of(files.begin(), files.end(), [](const Record& r) { return !r.listed; });
}

bool SameView(const std::vector<Entry>& a, const std::vector<Entry>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Entry& x, const Entry& y) {
        return x.name == y.name && x.file == y.file && x.title == y.title && x.adult == y.adult && x.state == y.state &&
               x.why == y.why && x.unread == y.unread;
    });
}

// The `.mvskin` files of the folder, by name; nothing read.
std::vector<Record> ListFolder() {
    std::vector<Record> out;
    const std::wstring& data = coop::data_place::PersonalDir();
    if (data.empty()) return out;
    std::error_code ec;
    for (fs::directory_iterator it(fs::path(data) / L"skins", ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        if (it->symlink_status(e).type() != fs::file_type::regular) continue;
        if (::_wcsicmp(it->path().extension().c_str(), L".mvskin") != 0) continue;
        Record r;
        r.path = it->path();
        r.leaf = r.path.filename().wstring();
        r.size = it->file_size(e);
        if (e) {
            r.size = 0;
            r.unread = Unread::Unreadable;
        }
        r.time = it->last_write_time(e);
        out.push_back(std::move(r));
    }
    std::sort(out.begin(), out.end(),
              [](const Record& a, const Record& b) { return ::_wcsicmp(a.leaf.c_str(), b.leaf.c_str()) < 0; });
    return out;
}

std::string NameOf(const std::vector<uint8_t>& data) {
    uint8_t id[32];
    return coop::net::Sha256(data.data(), data.size(), id) ? coop::skins::FileSkinName(id) : std::string();
}

void Walk();

// Under mu: the walk has no job left. A Refresh asked meanwhile starts the next one, unless the worker is stopping.
void Finish(Store& s) {
    if (s.again && !worker::Stopping()) {
        s.again = false;
        worker::Post(worker::Queue::Library, &Walk);
    } else {
        s.walking = false;
        ue_wrap::game_thread::Post([] { Tell(News::WalkEnd); });
    }
}

// One file read and checked, its record set.
void CheckFile(const fs::path& path) {
    Store& s = Shared();
    struct Done {   // counted however the job ends
        Store& s;
        ~Done() {
            std::lock_guard<std::mutex> lk(s.mu);
            if (--s.checking == 0) Finish(s);
        }
    } done{s};

    std::vector<uint8_t> data;
    const Read read = ReadBytes(path, data);
    std::string name, title;
    bool adult = false;
    std::array<uint8_t, 32> id{};
    uint32_t bytes = 0;
    State state = State::Refused;
    bool judged = read != Read::Unreadable;
    Refusal why = Refusal::None;
    Unread unread = read == Read::TooLarge     ? Unread::TooLarge
                    : read == Read::Unreadable ? Unread::Unreadable
                    : data.empty()             ? Unread::Empty
                                               : Unread::No;
    if (read == Read::Ok) {
        Skin skin;
        const Refusal refused = Check(data.data(), data.size(), skin);
        judged = refused != Refusal::NoJudgement;
        if (unread == Unread::No) why = refused;
        if (refused == Refusal::None) {
            state = State::Ready;
            name = coop::skins::FileSkinName(skin.id);
            title = std::move(skin.title);
            adult = skin.adult;
            id = skin.id;
            bytes = static_cast<uint32_t>(data.size());
        } else {
            name = NameOf(data);
            UE_LOGW("skin_library: %s is refused: %s", ue_wrap::log::Text(path.filename().wstring()).c_str(),
                    RefusalName(refused));
        }
    } else {
        UE_LOGW("skin_library: %s is refused: it %s", ue_wrap::log::Text(path.filename().wstring()).c_str(),
                read == Read::TooLarge ? "is too large" : "cannot be read");
    }

    std::lock_guard<std::mutex> lk(s.mu);
    const std::vector<Entry> before = ViewOf(s.files);
    for (Record& r : s.files) {
        if (r.path != path) continue;
        r.name = std::move(name);
        r.title = std::move(title);
        r.adult = adult;
        r.state = state;
        r.id = id;
        r.bytes = bytes;
        r.unjudged = !judged;
        r.why = why;
        r.unread = unread;
        break;
    }
    if (!SameView(before, ViewOf(s.files))) PostView(s);
}

void Walk() {
    Store& s = Shared();
    struct Ended {   // a walk that left no check job is over, however its own job ends
        Store& s;
        ~Ended() {
            std::lock_guard<std::mutex> lk(s.mu);
            if (s.checking == 0) Finish(s);
        }
    } ended{s};
    std::vector<Record> fresh = ListFolder();
    std::vector<Record> old;
    std::string pick;
    {
        std::lock_guard<std::mutex> lk(s.mu);
        old = s.files;
        pick = s.pick;
    }
    std::map<std::wstring, const Record*> known;
    for (const Record& r : old) known.emplace(r.leaf, &r);
    for (Record& r : fresh) {
        const auto it = known.find(r.leaf);
        if (it != known.end() && it->second->size == r.size && it->second->time == r.time && !it->second->unjudged) {
            r.name = it->second->name;
            r.title = it->second->title;
            r.adult = it->second->adult;
            r.state = it->second->state;
            r.id = it->second->id;
            r.bytes = it->second->bytes;
            r.why = it->second->why;
            r.unread = it->second->unread;
        } else if (r.size == 0 || r.size > kMaxBytes) {
            r.state = State::Refused;  // unread: its size says it
            if (r.unread == Unread::No) r.unread = r.size == 0 ? Unread::Empty : Unread::TooLarge;
        }
    }
    // The pick's file, when no record has its name yet: the files are hashed until it is found.
    const bool picked = coop::skins::IsFileSkin(pick) &&
                        std::any_of(fresh.begin(), fresh.end(), [&](const Record& r) { return r.name == pick; });
    if (coop::skins::IsFileSkin(pick) && !picked) {
        std::vector<uint8_t> data;
        for (Record& r : fresh) {
            if (worker::Stopping()) return;
            if (!r.name.empty() || r.state != State::Checking || ReadBytes(r.path, data) != Read::Ok) continue;
            r.name = NameOf(data);
            if (r.name == pick) break;
        }
    }
    std::vector<fs::path> todo;
    for (size_t i = 0; i < fresh.size(); ++i) {
        Record& r = fresh[i];
        r.listed = i < kMaxListed || (coop::skins::IsFileSkin(pick) && r.name == pick);
        if (!r.listed || r.state != State::Checking) continue;
        if (r.name == pick && !pick.empty()) todo.insert(todo.begin(), r.path);  // the pick's first
        else todo.push_back(r.path);
    }

    std::lock_guard<std::mutex> lk(s.mu);
    const std::vector<Entry> before = ViewOf(s.files);
    const bool beyondBefore = Beyond(s.files);
    s.files = std::move(fresh);
    s.walked = pick;
    const std::vector<Entry> after = ViewOf(s.files);
    if (!SameView(before, after) || beyondBefore != Beyond(s.files)) {
        PostView(s);
        UE_LOGI("skin_library: %zu skin file(s), %zu listed, %zu to check", s.files.size(), after.size(), todo.size());
    }
    for (const fs::path& path : todo) {
        worker::Post(worker::Queue::Library, [path] { CheckFile(path); });
        ++s.checking;  // counted as posted, so a throw between two waits for no job that was never queued
    }
}

}  // namespace

void Refresh(const std::string& pick) {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    s.pick = pick;
    if (s.walking) {
        s.again = true;
        return;
    }
    s.walking = true;
    worker::Post(worker::Queue::Library, &Walk);
}

bool Walking() {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.walking;
}

bool More() {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    return Beyond(s.files);
}

std::vector<Entry> Entries() {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    return ViewOf(s.files);
}

bool Find(const std::string& name, State& state, fs::path* path) {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    for (const Record& r : s.files) {
        if (!r.listed || r.name != name) continue;
        state = r.state;
        if (path) *path = r.path;
        return true;
    }
    return false;
}

bool Find(const std::string& name, Entry& out, fs::path* path) {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    for (const Record& r : s.files) {
        if (!r.listed || r.name != name) continue;
        out = EntryOf(r);
        if (path) *path = r.path;
        return true;
    }
    return false;
}

void Subscribe(NewsFn fn) {
    if (!fn) return;
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    for (size_t i = 0; i < s.subscribed; ++i)
        if (s.subscribers[i] == fn) return;
    if (s.subscribed == s.subscribers.size()) {
        UE_LOGE("skin_library: more than %zu subscribers -- one is told nothing", s.subscribers.size());
        return;
    }
    s.subscribers[s.subscribed++] = fn;
}

std::string WalkedFor() {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.walked;
}

std::vector<fs::path> FilesOf(const std::string& name) {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    std::vector<fs::path> out;
    for (const Record& r : s.files)
        if (!name.empty() && r.name == name) out.push_back(r.path);
    return out;
}

bool RefusedFile(const std::string& leaf, FileMark& out) {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    for (const Record& r : s.files) {
        if (r.state != State::Refused || coop::text::ToUtf8(r.leaf) != leaf) continue;
        out = {r.path, r.size, r.time};
        return true;
    }
    return false;
}

void Distrust(const std::string& name) {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    for (Record& r : s.files)
        if (r.name == name) r.unjudged = true;
}

std::string TitleOf(const std::string& name) {
    Store& s = Shared();
    std::lock_guard<std::mutex> lk(s.mu);
    for (const Record& r : s.files)
        if (r.listed && r.state == State::Ready && r.name == name) return r.title;
    return {};
}

Read ReadBytes(const fs::path& path, std::vector<uint8_t>& out) {
    out.clear();
    std::ifstream in(path, std::ios::binary);
    if (!in) return Read::Unreadable;
    out.resize(kMaxBytes + 1);
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    const size_t got = static_cast<size_t>(in.gcount());
    if (in.bad() || got > kMaxBytes) {
        out.clear();
        return in.bad() ? Read::Unreadable : Read::TooLarge;
    }
    out.resize(got);
    return Read::Ok;
}

}  // namespace coop::skin_file::library
