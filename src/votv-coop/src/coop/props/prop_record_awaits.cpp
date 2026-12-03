// coop/props/prop_record_awaits.cpp -- see coop/props/prop_record_awaits.h.

#include "coop/props/prop_record_awaits.h"

#include "coop/props/prop_save_data.h"   // Covers
#include "ue_wrap/core/log.h"

#include <chrono>
#include <map>

namespace coop::prop_record_awaits {
namespace {

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Keys the host spawned from a client's intent and whose record is still in flight behind it. Each
// row names WHO is owed and until WHEN: without both, a client that drops, an intent the rate bound
// refuses, or a prop that dies first would silence this key's publisher for the rest of the session
// -- including the join seed, so a later joiner would never get that prop's record at all.
constexpr size_t   kMaxAwaiting   = 256;
constexpr uint64_t kAwaitTimeoutMs = 15000;   // an intent rides one FIFO behind its spawn; 15 s is generous
struct Await { uint8_t senderSlot = 0; uint64_t deadlineMs = 0; };
std::map<std::wstring, Await> g_awaiting;
uint32_t g_awaitsExpired = 0;   // [dev] waits that ran out, for a drill's read

}  // namespace

void ExpectRecordFor(void* actor, const std::wstring& key, uint8_t senderSlot) {
    if (key.empty() || !coop::prop_save_data::Covers(actor)) return;   // no record of its own here: none is owed
    if (g_awaiting.size() >= kMaxAwaiting && !g_awaiting.count(key)) {
        // OLDEST, not lexicographically first: evicting by key order drops a wait minted seconds
        // ago and keeps a stale one, which is the opposite of what a cap is for.
        auto oldest = g_awaiting.begin();
        for (auto it = g_awaiting.begin(); it != g_awaiting.end(); ++it)
            if (it->second.deadlineMs < oldest->second.deadlineMs) oldest = it;
        g_awaiting.erase(oldest);
    }
    Await a;
    a.senderSlot = senderSlot;
    a.deadlineMs = NowMs() + kAwaitTimeoutMs;
    g_awaiting[key] = a;
}

bool AwaitsRecordFrom(const std::wstring& key, uint8_t senderSlot) {
    const auto it = g_awaiting.find(key);
    return it != g_awaiting.end() && it->second.senderSlot == senderSlot && NowMs() < it->second.deadlineMs;
}

// True while the author's record for this key has not landed here. A wait that has run out is
// dropped here rather than lingering: an intent can be lost to a refused rate window, a malformed
// body, a dropped peer or a prop that died first, or sit parked on an apply that keeps failing, and
// a key nobody clears would silence this lane's publisher for that prop for the rest of the session
// -- the join seed included.
bool StillAwaited(const std::wstring& key) {
    auto it = g_awaiting.find(key);
    if (it == g_awaiting.end()) return false;
    if (NowMs() < it->second.deadlineMs) return true;
    UE_LOGW("prop_save_data: waited %llu ms for slot %u's record for key '%ls' and it never landed "
            "-- publishing this key again from what the host has",
            static_cast<unsigned long long>(kAwaitTimeoutMs),
            static_cast<unsigned>(it->second.senderSlot), key.c_str());
    ++g_awaitsExpired;
    g_awaiting.erase(it);
    return false;
}

void EndAwaitFrom(const std::wstring& key, uint8_t senderSlot) {
    const auto it = g_awaiting.find(key);
    if (it != g_awaiting.end() && it->second.senderSlot == senderSlot) g_awaiting.erase(it);
}

bool Awaited(const std::wstring& key) { return g_awaiting.count(key) != 0; }

bool EndLanded(const std::wstring& key, int onlySlot) {
    const auto it = g_awaiting.find(key);
    if (it == g_awaiting.end() || (onlySlot >= 0 && it->second.senderSlot != onlySlot)) return false;
    g_awaiting.erase(it);
    return true;
}

void OnDisconnect() { g_awaiting.clear(); }

void OnPeerGone(uint8_t senderSlot) {
    for (auto it = g_awaiting.begin(); it != g_awaiting.end();) {
        if (it->second.senderSlot == senderSlot) it = g_awaiting.erase(it);
        else ++it;
    }
}

namespace dev {
uint32_t AwaitsExpired() { return g_awaitsExpired; }
}  // namespace dev

}  // namespace coop::prop_record_awaits
