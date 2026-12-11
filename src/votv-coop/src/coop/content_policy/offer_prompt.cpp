// coop/content_policy/offer_prompt.cpp -- see coop/content_policy/offer_prompt.h.

#include "coop/content_policy/offer_prompt.h"

#include <atomic>
#include <mutex>

namespace coop::content_policy::offer_prompt {
namespace {

std::mutex        g_mu;
Snapshot          g_shared;
std::atomic<bool> g_open{false};

void Put(const offer::Entry& e) {
    const size_t i = static_cast<size_t>(e.kind);
    g_shared.entry[i] = e;
    g_shared.present[i] = true;
}

}  // namespace

void Arm(uint64_t token, const std::string& hostKey, const std::string& nick, const offer::Entry* entries, size_t count) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_shared = Snapshot{};
    g_shared.hostKey = hostKey;
    g_shared.nick = nick;
    g_shared.token = token;
    for (size_t i = 0; i < count; ++i) Put(entries[i]);
    g_open.store(true, std::memory_order_release);
}

void Merge(const offer::Entry* entries, size_t count) {
    std::lock_guard<std::mutex> lk(g_mu);
    for (size_t i = 0; i < count; ++i) Put(entries[i]);
}

bool IsOpen() { return g_open.load(std::memory_order_relaxed); }

bool Read(Snapshot& out) {
    if (!g_open.load(std::memory_order_acquire)) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    out = g_shared;
    return true;
}

// No lock: the overlay's re-fault guard calls this after a fault inside Render, and the window's open flag is all it
// must clear.
void Clear() { g_open.store(false, std::memory_order_release); }

void PostAnswer(const Snapshot& snap, const server_memory::Answer (&choices)[kKindCount], bool remember) {
    g_open.store(false, std::memory_order_release);
    offer::SubmitAnswer(snap.token, snap.hostKey, snap.nick, choices, remember);
}

}  // namespace coop::content_policy::offer_prompt
