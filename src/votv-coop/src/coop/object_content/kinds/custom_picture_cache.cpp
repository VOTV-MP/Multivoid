// coop/object_content/kinds/custom_picture_cache.cpp -- the host's announce cache (see coop/object_content/kinds/custom_picture.h,
// custom_picture_host.cpp): the picture table as announced, and the encoded bytes a client's ask is answered from.
//
// The bytes are kept for at most kCacheMax ids. Past it the oldest COLD entry (no warm row names it) goes with its cold rows, a warm
// one only when every entry is warm, and never bytes a slot's queue or stream names (MTA keeps a file's checksum for the resource's
// life, CResourceStartPacket.cpp:106). The queue of keys to read, the encode and the announcing are custom_picture_host.cpp's.

#include "custom_picture_detail.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace coop::object_content::custom_picture::host {
namespace {

std::vector<std::pair<Id, BytesPtr>> g_cache;   // oldest first
std::vector<Announced>               g_rows;    // the picture table, as announced, oldest first

bool ServedNow(const Id& id) { return coop::content_fetch::IsServing(kFileKind, id); }
ServingFn g_serving = &ServedNow;   // the selftests put their own answer in its place

wchar_t Lower(wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + (L'a' - L'A')) : c; }

// Whether a warm row names the id: a cached entry no warm row names is cold.
bool IdWarm(const Id& id) {
    return std::any_of(g_rows.begin(), g_rows.end(), [&id](const Announced& a) { return !a.cold && a.row.id == id; });
}

}  // namespace

std::wstring KeyOf(names::List list, const std::wstring& name) {
    std::wstring key(1, static_cast<wchar_t>(L'0' + static_cast<int>(list)));
    for (const wchar_t c : name) key.push_back(Lower(c));
    return key;
}

std::vector<Announced>& Rows() { return g_rows; }

void SetServingProbe(ServingFn fn) { g_serving = fn ? fn : &ServedNow; }

void EraseCache(const Id& id) {
    for (auto it = g_cache.begin(); it != g_cache.end(); ++it) {
        if (it->first != id) continue;
        g_cache.erase(it);
        return;
    }
}

Announced* RowOf(const std::wstring& key) {
    for (Announced& a : g_rows)
        if (a.key == key) return &a;
    return nullptr;
}

bool IdNamed(const Id& id) {
    return std::any_of(g_rows.begin(), g_rows.end(), [&id](const Announced& a) { return a.row.id == id; });
}

void EraseRow(const std::wstring& key) {
    for (auto it = g_rows.begin(); it != g_rows.end(); ++it) {
        if (it->key != key) continue;
        const Id id = it->row.id;
        g_rows.erase(it);
        if (!IdNamed(id)) EraseCache(id);
        return;
    }
}

bool EvictColdRow() {
    for (const Announced& a : g_rows) {
        if (!a.cold) continue;
        const Id id = a.row.id;
        const auto named = std::count_if(g_rows.begin(), g_rows.end(), [&id](const Announced& o) { return o.row.id == id; });
        if (named == 1 && g_serving(id)) continue;
        const std::wstring key = a.key;   // a copy: the erase ends the row it came from
        EraseRow(key);
        DrainWaiting();
        return true;
    }
    return false;
}

// Room for one more: the oldest COLD entry (no warm row names it) goes with its cold rows, a warm one only when all are warm. Bytes
// a slot's queue or stream names are never dropped, so when each is named the cache is one over its bound until a Want ends.
void Offer(const Id& id, BytesPtr bytes) {
    if (!bytes) return;
    for (auto it = g_cache.begin(); it != g_cache.end(); ++it) {
        if (it->first != id) continue;
        g_cache.erase(it);   // announced again: it is the newest
        break;
    }
    if (g_cache.size() >= kCacheMax) {
        auto victim = g_cache.end();
        for (auto it = g_cache.begin(); it != g_cache.end() && victim == g_cache.end(); ++it)
            if (!IdWarm(it->first) && !g_serving(it->first)) victim = it;
        for (auto it = g_cache.begin(); it != g_cache.end() && victim == g_cache.end(); ++it)
            if (!g_serving(it->first)) victim = it;
        if (victim != g_cache.end()) {
            const Id gone = victim->first;
            g_cache.erase(victim);
            g_rows.erase(std::remove_if(g_rows.begin(), g_rows.end(), [&gone](const Announced& a) { return a.cold && a.row.id == gone; }),
                         g_rows.end());
            DrainWaiting();
        }
    }
    g_cache.emplace_back(id, std::move(bytes));
}

BytesPtr BytesOf(const Id& id) {
    if (BytesPtr forged = forge::BytesOf(id)) return forged;   // [dev] picture_forge: the hostile host's answer, null when it is off
    for (const auto& e : g_cache)
        if (e.first == id) return e.second;
    return nullptr;
}

size_t Cached() { return g_cache.size(); }

bool HasOffer() {
    return std::any_of(g_rows.begin(), g_rows.end(), [](const Announced& a) { return !a.cold; });
}

bool IsAnnounced(names::List list, const std::wstring& name) { return RowOf(KeyOf(list, name)) != nullptr; }

bool IdOf(names::List list, const std::wstring& name, Id& out) {
    const Announced* const a = RowOf(KeyOf(list, name));
    if (a) out = a->row.id;
    return a != nullptr;
}

void ClearCache() {
    g_cache.clear();
    g_rows.clear();
}

void SelfTestCache(const std::function<void(bool, const char*)>& check) {
    Clear();
    const BytesPtr blob = std::make_shared<const coop::net::bulk::Bytes>(coop::net::bulk::Bytes(4, 1));
    auto idOf = [](size_t n) {
        Id id{};
        id[0] = static_cast<uint8_t>(n);
        id[1] = static_cast<uint8_t>(n >> 8);
        return id;
    };
    check(!BytesOf(idOf(1)), "an id never announced has no bytes");
    Offer(idOf(1), blob);
    check(BytesOf(idOf(1)) == blob && Cached() == 1, "an announced id's bytes are kept");
    Offer(idOf(1), blob);
    check(Cached() == 1, "an id announced again is kept once");
    for (size_t i = 2; i <= kCacheMax + 1; ++i) Offer(idOf(i), blob);
    check(Cached() == kCacheMax && !BytesOf(idOf(1)) && BytesOf(idOf(kCacheMax + 1)),
          "past kCacheMax the oldest id is forgotten");
    Offer(idOf(2), blob);
    Offer(idOf(1000), blob);
    check(BytesOf(idOf(2)) && !BytesOf(idOf(3)), "an id announced again is the newest, not the next forgotten");
    Clear();
    check(Cached() == 0, "a world change empties the cache");

    // The cache drops cold entries first, oldest first, a warm one only when every entry is warm, and never bytes a slot is being
    // served.
    for (size_t i = 0; i < kCacheMax; ++i) {
        Announced a;
        a.row.list = names::List::Posters;
        a.row.name = std::to_wstring(i) + L".png";
        a.key = KeyOf(a.row.list, a.row.name);
        a.row.id = idOf(i + 1);
        a.cold = i == 3;
        g_rows.push_back(a);
        Offer(a.row.id, blob);
    }
    Offer(idOf(100), blob);
    check(Cached() == kCacheMax && BytesOf(idOf(1)) && !BytesOf(idOf(4)) && g_rows.size() == kCacheMax - 1,
          "a full cache drops a cold entry and its cold row before the oldest warm one");
    Announced extra;
    extra.row.list = names::List::Posters;
    extra.row.name = L"100.png";
    extra.key = KeyOf(extra.row.list, extra.row.name);
    extra.row.id = idOf(100);
    g_rows.push_back(extra);
    g_rows[0].cold = true;
    SetServingProbe([](const Id& id) { return id[0] == 1 && id[1] == 0; });   // idOf(1) is being served
    Offer(idOf(101), blob);
    check(BytesOf(idOf(1)) && !BytesOf(idOf(2)), "bytes a slot is being served are not dropped: the oldest unserved entry goes");
    SetServingProbe(nullptr);
    Clear();
}

}  // namespace coop::object_content::custom_picture::host
