// coop/object_content/kinds/custom_picture_want.cpp -- the asks a client has outstanding for custom pictures (see
// coop/object_content/kinds/custom_picture.h). A client is sent a picture only after it asked for that id: the stream's
// admit finds the ask by the stream's key (the id's first 8 bytes) and CONSUMES it, so a stream nobody asked for, and a
// second stream for one ask, never reach the decoder. MTA's resource downloads are answered to the one request that named
// them (CResourceFileDownloadManager.cpp), and Source's downloads likewise (cl_downloadfilter); ours is one ask per id.
//
// One mutex: the game thread writes the table (Add, End, Clear) and the net thread's admit reads and consumes. A world
// change clears the table and bumps a generation; a stream admitted before it is dropped at its apply by the generation.

#include "custom_picture_detail.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <unordered_map>

namespace coop::object_content::custom_picture::want {
namespace {

struct Ask {
    uint32_t bytes = 0;         // the host's announced size: a stream may not be longer
    bool     streaming = false; // its stream was admitted: the ask is consumed
};

std::mutex                                   g_mu;
std::unordered_map<Id, Ask, IdHash>          g_asks;
std::unordered_map<Key, Id>                  g_byPrefix;   // the stream's key to the id it asks for
uint32_t                                     g_generation = 1;
std::atomic<uint32_t>                        g_refused{0};

}  // namespace

Added Add(const Id& id, uint32_t bytes) {
    // The store is the game thread's alone: asked before the net thread's lock is taken.
    const store::Standing standing = store::StandingOf(id);
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_asks.find(id) != g_asks.end()) return Added::Known;
    if (standing == store::Standing::Held || standing == store::Standing::Refused) return Added::Refused;
    if (standing == store::Standing::Collides) return Added::Collides;
    if (g_byPrefix.find(PrefixOf(id)) != g_byPrefix.end()) return Added::Collides;
    if (g_asks.size() >= kMaxWants) return Added::Full;
    g_asks[id] = Ask{bytes, false};
    g_byPrefix[PrefixOf(id)] = id;
    return Added::New;
}

bool Admit(Key key, uint32_t totalBytes, Expected& expected) {
    std::lock_guard<std::mutex> lk(g_mu);
    const auto byPrefix = g_byPrefix.find(key);
    if (byPrefix != g_byPrefix.end()) {
        Ask& ask = g_asks[byPrefix->second];
        // A stream longer than announced is refused and leaves the ask to a stream that is not.
        if (!ask.streaming && totalBytes <= ask.bytes) {
            ask.streaming = true;
            expected.set = true;
            expected.generation = g_generation;
            for (size_t i = 0; i < kIdBytes; ++i) expected.id[i] = byPrefix->second[i];
            return true;
        }
    }
    g_refused.fetch_add(1, std::memory_order_relaxed);
    return false;
}

void End(const Id& id, uint32_t generation) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (generation != g_generation) return;   // a world change ended it already
    if (g_asks.erase(id) != 0) g_byPrefix.erase(PrefixOf(id));
}

void Clear() {
    std::lock_guard<std::mutex> lk(g_mu);
    g_asks.clear();
    g_byPrefix.clear();
    ++g_generation;
}

uint32_t Generation() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_generation;
}

bool Current(uint32_t generation) { return generation == Generation(); }

size_t Count() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_asks.size();
}

uint32_t TakeRefused() { return g_refused.exchange(0, std::memory_order_relaxed); }

// ---- the boot selftest ----

namespace {

Id MakeId(uint8_t first, uint8_t last = 0) {
    Id id{};
    id[0] = first;
    id[7] = 0x11;
    id[31] = last;
    return id;
}

}  // namespace

void SelfTest(const std::function<void(bool, const char*)>& check) {
    Clear();
    TakeRefused();
    const Id a = MakeId(1), b = MakeId(2);
    Expected e;
    check(!Admit(PrefixOf(a), 100, e) && !e.set, "a stream with no ask is refused");
    check(Add(a, 1000) == Added::New && Count() == 1, "an ask is held");
    check(Add(a, 1000) == Added::Known, "an id is asked for once");
    Id twin = a;
    twin[31] = 9;   // the same first 8 bytes, another id
    check(Add(twin, 1000) == Added::Collides && Count() == 1, "an id whose first 8 bytes another ask holds is not asked for");
    check(!Admit(PrefixOf(b), 100, e), "a stream whose key is not an ask's is refused");
    check(!Admit(PrefixOf(a), 1001, e) && !e.set, "a stream longer than the host announced is refused");
    check(Admit(PrefixOf(a), 1000, e) && e.set && std::equal(a.begin(), a.end(), e.id) && e.generation == Generation(),
          "a stream the announced size answers the ask, and carries the id it asked for");
    Expected again;
    check(!Admit(PrefixOf(a), 1000, again) && !again.set, "a second stream for the ask is refused: the ask is consumed");
    check(Count() == 1, "a consumed ask is held until its stream ends");
    check(Current(e.generation), "the ask's generation is the current one");
    End(a, e.generation);
    check(Count() == 0 && !Admit(PrefixOf(a), 1000, again), "an ended ask is gone and answers nothing");
    check(Add(a, 500) == Added::New, "an id whose ask ended may be asked for again (an evicted picture)");

    // A world change ends every ask and makes what was admitted before it a past generation's.
    check(Admit(PrefixOf(a), 500, e), "an ask answered before the world changes");
    const uint32_t before = e.generation;
    Clear();
    check(Count() == 0 && !Current(before) && Generation() != before, "a world change drops every ask and moves the generation on");
    check(Add(a, 500) == Added::New, "the new world asks again");
    End(a, before);
    check(Count() == 1, "the end of a past world's stream ends nothing of this one's");
    Clear();

    // An id the store refused is never asked for again, nor is another id of the same name.
    store::Clear();
    store::Refuse(a);
    check(Add(a, 500) == Added::Refused && Count() == 0, "an id refused for the session is never asked for again");
    check(Add(twin, 500) == Added::Collides && Count() == 0, "an id sharing a refused id's name is not asked for");
    check(Add(b, 500) == Added::New, "an id nothing names is asked for");
    store::Clear();
    Clear();

    for (size_t i = 0; i < kMaxWants; ++i) {
        Id id{};
        id[0] = static_cast<uint8_t>(i);
        id[1] = static_cast<uint8_t>(i >> 8);
        id[2] = 0x7F;
        if (Add(id, 10) != Added::New) {
            check(false, "the table holds kMaxWants asks");
            break;
        }
    }
    Id extra{};
    extra[2] = 0x7E;
    check(Count() == kMaxWants && Add(extra, 10) == Added::Full, "the table holds at most kMaxWants asks");
    Clear();
    check(TakeRefused() >= 4 && TakeRefused() == 0, "the refusals at admit are counted for the tally, once");
}

}  // namespace coop::object_content::custom_picture::want
