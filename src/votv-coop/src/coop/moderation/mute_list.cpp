// coop/moderation/mute_list.cpp -- see coop/moderation/mute_list.h.

#include "coop/moderation/mute_list.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/moderation/record_file.h"
#include "ue_wrap/core/log.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

namespace coop::mute_list {

using coop::moderation::MayChange;
using coop::moderation::RecordWrite;

namespace {

using coop::record_file::IsHex32;
using coop::record_file::IsLowerHex32;
using coop::record_file::ReadString;
using coop::record_file::SetField;

Entry* FindById(std::vector<Entry>& set, std::string_view id) {
    for (auto& e : set)
        if (id == e.id) return &e;
    return nullptr;
}

bool Ended(const Entry& e, long long nowUnix) { return e.untilUnix != 0 && nowUnix >= e.untilUnix; }

// A record's time field. False when the field is present and not a whole number; absent leaves `out`.
bool ReadTime(const nlohmann::json& rec, const char* key, long long* out) {
    const auto it = rec.find(key);
    if (it == rec.end()) return true;
    if (!it->is_number_integer()) return false;
    *out = it->get<long long>();
    return true;
}

Store& Session() {
    static Store store;
    return store;
}

}  // namespace

bool ParseMutes(std::string_view json, std::vector<Entry>* out, std::vector<std::string>* problems,
                int* skipped) {
    using Json = nlohmann::json;
    out->clear();
    problems->clear();
    *skipped = 0;
    const Json root = Json::parse(json.begin(), json.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) return false;
    const auto mutes = root.find("mutes");
    if (mutes == root.end() || !mutes->is_array()) return false;

    int n = -1;
    for (const Json& rec : *mutes) {
        ++n;
        auto skip = [&](const char* field) {
            ++*skipped;
            problems->push_back("record " + std::to_string(n) + " skipped (" + field + ")");
        };
        if (!rec.is_object()) { skip("record"); continue; }

        std::string id, nick, reason;
        long long muted = 0, until = 0;
        {
            const auto it = rec.find("id");
            if (it == rec.end() || !it->is_string() || !IsHex32(it->get_ref<const std::string&>())) {
                skip("id");
                continue;
            }
            id = it->get<std::string>();
            for (char& c : id)
                if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
        }
        if (!ReadString(rec, "nick", &nick)) { skip("nick"); continue; }
        if (!ReadString(rec, "reason", &reason)) { skip("reason"); continue; }
        if (!ReadTime(rec, "muted", &muted)) { skip("muted"); continue; }
        if (!ReadTime(rec, "until", &until)) { skip("until"); continue; }

        Entry e;
        SetField(e.id, id);
        SetField(e.nick, nick);
        SetField(e.reason, reason);
        e.mutedUnix = muted;
        e.untilUnix = until;
        coop::record_file::ReadMaker(rec, e.by);
        if (Entry* prior = FindById(*out, id)) {
            problems->push_back("record " + std::to_string(n) + " repeats an id");
            *prior = e;
        } else {
            out->push_back(e);
        }
    }
    return true;
}

std::string SerializeMutes(const std::vector<Entry>& in) {
    using Json = nlohmann::ordered_json;
    Json arr = Json::array();
    for (const auto& e : in) {
        Json rec = Json::object();
        rec["id"] = std::string(e.id);
        rec["nick"] = std::string(e.nick);
        rec["reason"] = std::string(e.reason);
        rec["muted"] = e.mutedUnix;
        rec["until"] = e.untilUnix;
        rec["by"] = std::string(e.by);
        arr.push_back(std::move(rec));
    }
    Json root = Json::object();
    root["mutes"] = std::move(arr);
    return root.dump(2, ' ', false, Json::error_handler_t::replace);
}

// The count and the earliest end follow every change of the set. Caller holds setMutex_.
void Store::PublishLocked() {
    long long earliest = 0;
    for (const Entry& e : set_)
        if (e.untilUnix != 0 && (earliest == 0 || e.untilUnix < earliest)) earliest = e.untilUnix;
    earliestEnd_.store(earliest, std::memory_order_release);
    count_.store(set_.size(), std::memory_order_relaxed);
}

// Write the whole set to mutes.json. Caller holds writeMutex_ and NOT setMutex_: the set was copied under it
// and released, so the copy order is the write order and a Find never waits on the disk.
void Store::WriteFile(const std::vector<Entry>& copy) {
    if (IsReadOnly()) {
        UE_LOGW("mute_list: the file is read-only this session -- this change holds until the host stops");
        return;
    }
    if (serverDir_.empty()) {
        unwritten_.store(true, std::memory_order_release);
        return;
    }
    const fs::path path = fs::path(serverDir_) / L"mutes.json";
    const atomic_file::Result r = atomic_file::Write(path, SerializeMutes(copy), atomic_file::Mode::Replace,
                                                     atomic_file::Sync::ToDisk);
    unwritten_.store(!r.ok(), std::memory_order_release);
    if (!r.ok())
        UE_LOGE("mute_list: could not write %s (%s) -- the change holds for this session only",
                ue_wrap::log::Text(path.wstring()).c_str(), atomic_file::Describe(r).c_str());
}

void Store::Load(const std::wstring& serverDir) {
    std::lock_guard<std::mutex> w(writeMutex_);
    serverDir_ = serverDir;
    readOnly_.store(false, std::memory_order_release);
    unwritten_.store(false, std::memory_order_release);

    std::vector<Entry> loaded;
    if (!serverDir.empty()) {
        const fs::path path = fs::path(serverDir) / L"mutes.json";
        const coop::record_file::WholeFile file = coop::record_file::ReadWhole(path);
        if (file.state != coop::record_file::FileState::Absent) {
            std::vector<std::string> problems;
            int skipped = 0;
            if (file.state == coop::record_file::FileState::Unreadable ||
                !ParseMutes(file.text, &loaded, &problems, &skipped)) {
                loaded.clear();
                readOnly_.store(true, std::memory_order_release);
                UE_LOGE("mute_list: %s is unreadable -- nobody is muted by it, and the file is not rewritten "
                        "this session", ue_wrap::log::Text(path.wstring()).c_str());
            } else {
                if (skipped > 0) readOnly_.store(true, std::memory_order_release);
                for (const auto& p : problems)
                    UE_LOGW("mute_list: %s: %s", ue_wrap::log::Text(path.wstring()).c_str(),
                            ue_wrap::log::Text(p).c_str());
                if (skipped > 0)
                    UE_LOGE("mute_list: %s has records this build cannot read -- the mutes it could read "
                            "hold, and the file is not rewritten this session",
                            ue_wrap::log::Text(path.wstring()).c_str());
                UE_LOGI("mute_list: loaded %zu mute(s) from %s", loaded.size(),
                        ue_wrap::log::Text(path.wstring()).c_str());
            }
        }
    }

    std::lock_guard<std::mutex> s(setMutex_);
    set_ = std::move(loaded);
    PublishLocked();
}

bool Store::Find(std::string_view playerId, long long nowUnix, Entry* out) const {
    if (!AnyMuted()) return false;
    std::lock_guard<std::mutex> s(setMutex_);
    for (const Entry& e : set_) {
        if (playerId != e.id) continue;
        if (Ended(e, nowUnix)) return false;
        if (out) *out = e;
        return true;
    }
    return false;
}

RecordWrite Store::Add(const char* playerId, const char* nick, const char* reason, long long mutedUnix,
                       long long untilUnix, const char* by) {
    if (!playerId || !IsLowerHex32(playerId)) {
        UE_LOGW("mute_list: refused a mute for a malformed id");
        return RecordWrite::Nothing;
    }
    Entry e;
    SetField(e.id, playerId);
    SetField(e.nick, nick ? nick : "");
    SetField(e.reason, reason ? reason : "");
    e.mutedUnix = mutedUnix;
    e.untilUnix = untilUnix;
    SetField(e.by, by ? by : "");

    std::lock_guard<std::mutex> w(writeMutex_);
    std::vector<Entry> copy;
    {
        std::lock_guard<std::mutex> s(setMutex_);
        if (Entry* prior = FindById(set_, playerId)) {
            if (!Ended(*prior, mutedUnix) && !MayChange(prior->by, e.by)) return RecordWrite::HostsRecord;
            *prior = e;
        } else {
            set_.push_back(e);
        }
        PublishLocked();
        copy = set_;
    }
    WriteFile(copy);
    return RecordWrite::Done;
}

RecordWrite Store::Remove(const char* playerId, long long nowUnix, const char* by) {
    if (!playerId || !playerId[0]) return RecordWrite::Nothing;
    std::lock_guard<std::mutex> w(writeMutex_);
    std::vector<Entry> copy;
    {
        std::lock_guard<std::mutex> s(setMutex_);
        const auto it = std::find_if(set_.begin(), set_.end(),
                                     [&](const Entry& e) { return std::string_view(playerId) == e.id; });
        if (it == set_.end()) return RecordWrite::Nothing;
        if (!Ended(*it, nowUnix) && !MayChange(it->by, by ? by : "")) return RecordWrite::HostsRecord;
        set_.erase(it);
        PublishLocked();
        copy = set_;
    }
    UE_LOGI("mute_list: unmuted %.8s... -- %zu remain", playerId, copy.size());
    WriteFile(copy);
    return RecordWrite::Done;
}

std::vector<Entry> Store::List() const {
    std::vector<Entry> out;
    {
        std::lock_guard<std::mutex> s(setMutex_);
        out = set_;
    }
    std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        return a.mutedUnix > b.mutedUnix;  // the newest mute first
    });
    return out;
}

size_t Store::DropEnded(long long nowUnix) {
    std::lock_guard<std::mutex> s(setMutex_);
    const size_t before = set_.size();
    set_.erase(std::remove_if(set_.begin(), set_.end(), [&](const Entry& e) { return Ended(e, nowUnix); }),
               set_.end());
    PublishLocked();
    return before - set_.size();
}

void Load(const std::wstring& serverDir) { Session().Load(serverDir); }
bool Persisted() { return Session().Persisted(); }
bool AnyMuted() { return Session().AnyMuted(); }
bool Find(std::string_view playerId, long long nowUnix, Entry* out) { return Session().Find(playerId, nowUnix, out); }
RecordWrite Add(const char* playerId, const char* nick, const char* reason, long long mutedUnix, long long untilUnix,
                const char* by) {
    return Session().Add(playerId, nick, reason, mutedUnix, untilUnix, by);
}
RecordWrite Remove(const char* playerId, long long nowUnix, const char* by) {
    return Session().Remove(playerId, nowUnix, by);
}
std::vector<Entry> List() { return Session().List(); }
long long EarliestEnd() { return Session().EarliestEnd(); }
size_t DropEnded(long long nowUnix) { return Session().DropEnded(nowUnix); }

}  // namespace coop::mute_list
