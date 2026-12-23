// coop/content_policy/offer_prompt.cpp -- see coop/content_policy/offer_prompt.h.

#include "coop/content_policy/offer_prompt.h"

#include "ue_wrap/core/game_thread.h"

#include <atomic>
#include <mutex>

namespace coop::content_policy::offer_prompt {
namespace {

std::mutex        g_mu;
Snapshot          g_shared;
std::atomic<bool> g_open{false};
std::atomic<ChangeListener> g_listener{nullptr};
std::atomic<AnswerObserver> g_observer{nullptr};

void Put(const offer::Entry& e) {
    const size_t i = static_cast<size_t>(e.kind);
    g_shared.entry[i] = e;
    g_shared.present[i] = true;
}

// Told outside the mutex, on the game thread: at once from it, posted from anywhere else (the shape of join_progress's notice
// listener, which end_reason_dialog follows).
void TellChanged() {
    const ChangeListener fn = g_listener.load(std::memory_order_acquire);
    if (!fn) return;
    if (ue_wrap::game_thread::IsGameThread()) fn();
    else ue_wrap::game_thread::Post([fn] { fn(); });
}

}  // namespace

void Arm(uint64_t token, const std::string& hostKey, const std::string& nick, const offer::Entry* entries, size_t count,
         bool reopened, uint32_t upTo) {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_shared = Snapshot{};
        g_shared.hostKey = hostKey;
        g_shared.nick = nick;
        g_shared.token = token;
        g_shared.upTo = upTo;
        g_shared.reopened = reopened;
        for (size_t i = 0; i < count; ++i) Put(entries[i]);
        g_open.store(true, std::memory_order_release);
    }
    TellChanged();
}

void Merge(const offer::Entry* entries, size_t count, uint32_t upTo) {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_shared.upTo = upTo;
        for (size_t i = 0; i < count; ++i) Put(entries[i]);
    }
    TellChanged();
}

bool IsOpen() { return g_open.load(std::memory_order_relaxed); }

bool Read(Snapshot& out) {
    if (!g_open.load(std::memory_order_acquire)) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    out = g_shared;
    return true;
}

// No lock: the window's open flag is all it must clear.
void Clear() {
    g_open.store(false, std::memory_order_release);
    TellChanged();
}

void SetChangeListener(ChangeListener listener) { g_listener.store(listener, std::memory_order_release); }

void SetAnswerObserver(AnswerObserver observer) { g_observer.store(observer, std::memory_order_release); }

void PostAnswer(const Snapshot& snap, const server_memory::Answer (&choices)[kKindCount], bool remember) {
    g_open.store(false, std::memory_order_release);
    if (const AnswerObserver observe = g_observer.load(std::memory_order_acquire)) observe(snap, choices, remember);
    offer::SubmitAnswer(snap.token, snap.hostKey, snap.nick, choices, remember, snap.upTo);
}

void Leave(const Snapshot& snap) {
    g_open.store(false, std::memory_order_release);
    offer::LeaveReopened(snap.token);
}

}  // namespace coop::content_policy::offer_prompt
