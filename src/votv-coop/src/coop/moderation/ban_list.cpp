// coop/moderation/ban_list.cpp -- see coop/moderation/ban_list.h.

#include "coop/moderation/ban_list.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/mod_data/legacy_note.h"
#include "coop/moderation/record_file.h"
#include "coop/moderation/store_observer.h"
#include "ue_wrap/core/log.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>

namespace fs = std::filesystem;

namespace coop::ban_list {

using coop::moderation::MayChange;
using coop::moderation::RecordWrite;

namespace {

// The WRITE mutex (outer): the disk write, the folder and the read-only mark. The SET mutex
// (inner): the set and its address index. Anything taking both takes the write mutex first.
std::mutex g_writeMutex;
std::wstring g_serverDir;              // guarded by g_writeMutex
std::atomic<bool> g_readOnly{false};   // written under g_writeMutex

std::mutex g_setMutex;
std::vector<Entry> g_set;              // guarded by g_setMutex
AddressIndex g_index;                  // guarded by g_setMutex

coop::moderation::StoreObserver g_observer;

using coop::record_file::IsHex32;
using coop::record_file::IsLowerHex32;
using coop::record_file::ReadString;
using coop::record_file::SetField;
using coop::record_file::ShortId;

Entry* FindById(std::vector<Entry>& set, std::string_view id) {
    for (auto& e : set)
        if (id == e.id) return &e;
    return nullptr;
}

// Write the whole set to bans.json. Caller holds g_writeMutex and NOT g_setMutex: the set was
// copied under it and released, so the copy order is the write order and admission never waits on
// the disk. Memory-only (no folder) and read-only stores write nothing.
void WriteFile(const std::vector<Entry>& copy) {
    if (g_readOnly.load(std::memory_order_acquire)) {
        UE_LOGW("ban_list: the file is read-only this session -- this change holds until the host stops");
        return;
    }
    if (g_serverDir.empty()) return;
    const fs::path path = fs::path(g_serverDir) / L"bans.json";
    const std::string text = SerializeBans(copy);
    const atomic_file::Result r =
        atomic_file::Write(path, text, atomic_file::Mode::Replace, atomic_file::Sync::ToDisk);
    if (!r.ok())
        UE_LOGE("ban_list: could not write %s (%s) -- the ban holds for this session only",
                ue_wrap::log::Text(path.wstring()).c_str(), atomic_file::Describe(r).c_str());
}

}  // namespace

bool IsBannableAddress(std::string_view a) {
    if (a.empty() || a == "::" || a == "0.0.0.0") return false;
    if (a == "::1" || a.substr(0, 4) == "127.") return false;
    return true;
}

AddressIndex BuildAddressIndex(const std::vector<Entry>& set) {
    AddressIndex index;
    for (const auto& e : set)
        if (IsBannableAddress(e.address)) index.emplace(e.address, e.id);
    return index;
}

const std::string* LookupAddress(const AddressIndex& index, std::string_view address) {
    if (!IsBannableAddress(address)) return nullptr;
    const auto it = index.find(std::string(address));
    return it == index.end() ? nullptr : &it->second;
}

bool ParseBans(std::string_view json, std::vector<Entry>* out, std::vector<std::string>* problems,
               int* skipped) {
    using Json = nlohmann::json;
    out->clear();
    problems->clear();
    *skipped = 0;
    const Json root = Json::parse(json.begin(), json.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) return false;
    const auto bans = root.find("bans");
    if (bans == root.end() || !bans->is_array()) return false;

    int n = -1;
    for (const Json& rec : *bans) {
        ++n;
        auto skip = [&](const char* field) {
            ++*skipped;
            problems->push_back("record " + std::to_string(n) + " skipped (" + field + ")");
        };
        if (!rec.is_object()) { skip("record"); continue; }

        std::string id, name, address, reason;
        long long since = 0;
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
        if (!ReadString(rec, "name", &name)) { skip("name"); continue; }
        if (!ReadString(rec, "address", &address)) { skip("address"); continue; }
        if (!ReadString(rec, "reason", &reason)) { skip("reason"); continue; }
        {
            const auto it = rec.find("since");
            if (it != rec.end()) {
                if (!it->is_number_integer()) { skip("since"); continue; }
                since = it->get<long long>();
            }
        }

        Entry e;
        SetField(e.id, id);
        SetField(e.nick, name);
        SetField(e.address, address);
        SetField(e.reason, reason);
        e.bannedUnix = since;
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

RecordWrite PutBan(std::vector<Entry>& set, const Entry& e) {
    if (Entry* prior = FindById(set, e.id)) {
        if (!MayChange(prior->by, e.by)) return RecordWrite::HostsRecord;
        *prior = e;
    } else {
        set.push_back(e);
    }
    return RecordWrite::Done;
}

RecordWrite LiftBan(std::vector<Entry>& set, std::string_view id, std::string_view by) {
    const auto it = std::find_if(set.begin(), set.end(), [&](const Entry& e) { return id == e.id; });
    if (it == set.end()) return RecordWrite::Nothing;
    if (!MayChange(it->by, by)) return RecordWrite::HostsRecord;
    set.erase(it);
    return RecordWrite::Done;
}

std::string SerializeBans(const std::vector<Entry>& in) {
    using Json = nlohmann::ordered_json;
    Json arr = Json::array();
    for (const auto& e : in) {
        Json rec = Json::object();
        rec["id"] = std::string(e.id);
        rec["name"] = std::string(e.nick);
        rec["address"] = std::string(e.address);
        rec["reason"] = std::string(e.reason);
        rec["since"] = e.bannedUnix;
        rec["by"] = std::string(e.by);
        arr.push_back(std::move(rec));
    }
    Json root = Json::object();
    root["bans"] = std::move(arr);
    return root.dump(2, ' ', false, Json::error_handler_t::replace);
}

namespace {

// Load's work, under the two locks.
void ReadSet(const std::wstring& serverDir) {
    std::lock_guard<std::mutex> w(g_writeMutex);
    g_serverDir = serverDir;
    g_readOnly.store(false, std::memory_order_release);

    coop::legacy_note::Once(coop::legacy_note::LegacyFile::BanList, L"multivoid-banlist.txt");

    std::vector<Entry> loaded;
    if (!serverDir.empty()) {
        const fs::path path = fs::path(serverDir) / L"bans.json";
        const coop::record_file::WholeFile file = coop::record_file::ReadWhole(path);
        if (file.state != coop::record_file::FileState::Absent) {
            std::vector<std::string> problems;
            int skipped = 0;
            if (file.state == coop::record_file::FileState::Unreadable ||
                !ParseBans(file.text, &loaded, &problems, &skipped)) {
                loaded.clear();
                g_readOnly.store(true, std::memory_order_release);
                UE_LOGE("ban_list: %s is unreadable -- no bans are enforced, and the file is not "
                        "rewritten this session", ue_wrap::log::Text(path.wstring()).c_str());
            } else {
                for (const auto& p : problems) UE_LOGW("ban_list: %s: %s", ue_wrap::log::Text(path.wstring()).c_str(), ue_wrap::log::Text(p).c_str());
                if (skipped > 0) {
                    g_readOnly.store(true, std::memory_order_release);
                    UE_LOGE("ban_list: %s has records this build cannot read -- the bans it could "
                            "read are enforced, and the file is not rewritten this session",
                            ue_wrap::log::Text(path.wstring()).c_str());
                }
                UE_LOGI("ban_list: loaded %zu ban(s) from %s", loaded.size(),
                        ue_wrap::log::Text(path.wstring()).c_str());
            }
        }
    }

    std::lock_guard<std::mutex> s(g_setMutex);
    g_set = std::move(loaded);
    g_index = BuildAddressIndex(g_set);
}

}  // namespace

void Load(const std::wstring& serverDir) {
    ReadSet(serverDir);
    g_observer.Tell();
}

void SetObserver(void (*fn)()) { g_observer.Set(fn); }

bool IsReadOnly() { return g_readOnly.load(std::memory_order_acquire); }

bool IsBanned(std::string_view playerId, std::string_view address, char* reasonOut, int reasonLen) {
    if (reasonOut && reasonLen > 0) reasonOut[0] = '\0';
    const char* key = nullptr;
    {
        std::lock_guard<std::mutex> s(g_setMutex);
        const Entry* hit = FindById(g_set, playerId);
        if (hit) {
            key = "id";
        } else if (const std::string* id = LookupAddress(g_index, address)) {
            hit = FindById(g_set, *id);
            if (hit) key = "address";
        }
        if (!hit) return false;
        if (reasonOut && reasonLen > 0)
            std::snprintf(reasonOut, static_cast<size_t>(reasonLen), "%s", hit->reason);
    }
    UE_LOGI("ban_list: refused %s... by %s", ShortId(playerId).text, key);
    return true;
}

RecordWrite Add(const char* playerId, const char* nick, const char* address, const char* reason,
                const char* by) {
    if (!playerId || !IsLowerHex32(playerId)) {
        UE_LOGW("ban_list: refused a ban for a malformed id");
        return RecordWrite::Nothing;
    }
    Entry e;
    SetField(e.id, playerId);
    SetField(e.nick, nick ? nick : "");
    if (address && IsBannableAddress(address)) SetField(e.address, address);
    SetField(e.reason, reason ? reason : "");
    e.bannedUnix = static_cast<long long>(::time(nullptr));
    SetField(e.by, by ? by : "");

    {
        std::lock_guard<std::mutex> w(g_writeMutex);
        std::vector<Entry> copy;
        {
            std::lock_guard<std::mutex> s(g_setMutex);
            const RecordWrite put = PutBan(g_set, e);
            if (put != RecordWrite::Done) return put;
            g_index = BuildAddressIndex(g_set);
            copy = g_set;
        }
        WriteFile(copy);
    }
    g_observer.Tell();
    return RecordWrite::Done;
}

RecordWrite Remove(const char* playerId, const char* by) {
    if (!playerId || !playerId[0]) return RecordWrite::Nothing;
    {
        std::lock_guard<std::mutex> w(g_writeMutex);
        std::vector<Entry> copy;
        {
            std::lock_guard<std::mutex> s(g_setMutex);
            const RecordWrite lifted = LiftBan(g_set, playerId, by ? by : "");
            if (lifted != RecordWrite::Done) return lifted;
            g_index = BuildAddressIndex(g_set);
            copy = g_set;
        }
        UE_LOGI("ban_list: unbanned %.8s... -- %zu remain", playerId, copy.size());
        WriteFile(copy);
    }
    g_observer.Tell();
    return RecordWrite::Done;
}

std::vector<std::string> IdsWithPrefix(std::string_view hexPrefix) {
    std::string prefix(hexPrefix);
    for (char& c : prefix)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    std::vector<std::string> out;
    std::lock_guard<std::mutex> s(g_setMutex);
    for (const Entry& e : g_set)
        if (std::string_view(e.id).substr(0, prefix.size()) == prefix) out.emplace_back(e.id);
    return out;
}

void GetSnapshot(std::vector<Entry>& out) {
    {
        std::lock_guard<std::mutex> s(g_setMutex);
        out = g_set;
    }
    std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        return a.bannedUnix > b.bannedUnix;  // most recent ban first
    });
}

}  // namespace coop::ban_list
