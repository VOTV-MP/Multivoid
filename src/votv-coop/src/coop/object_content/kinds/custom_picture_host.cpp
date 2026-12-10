// coop/object_content/kinds/custom_picture_host.cpp -- what the host has encoded and announced of its custom pictures (see
// coop/object_content/kinds/custom_picture.h): the encoded bytes of each picture in use, which a client's Want is answered from.
//
// The host keeps the bytes of at most kCacheMax pictures, the oldest forgotten past that: an id the host announced and no longer
// keeps is no longer answered (the client's Want is refused and tallied, and its pieces keep the game's own picture).

#include "custom_picture_detail.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

namespace coop::object_content::custom_picture::host {
namespace {

std::vector<std::pair<Id, BytesPtr>> g_cache;   // oldest first; game thread

}  // namespace

void Offer(const Id& id, BytesPtr bytes) {
    if (!bytes) return;
    for (auto it = g_cache.begin(); it != g_cache.end(); ++it) {
        if (it->first != id) continue;
        g_cache.erase(it);   // announced again: it is the newest
        break;
    }
    if (g_cache.size() >= kCacheMax) g_cache.erase(g_cache.begin());
    g_cache.emplace_back(id, std::move(bytes));
}

BytesPtr BytesOf(const Id& id) {
    for (const auto& e : g_cache)
        if (e.first == id) return e.second;
    return nullptr;
}

size_t Cached() { return g_cache.size(); }

void Clear() { g_cache.clear(); }

void SelfTest(const std::function<void(bool, const char*)>& check) {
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
}

}  // namespace coop::object_content::custom_picture::host
