// coop/moderation/store_observer.h -- the one observer slot of a host store (ban_list, seen_players): the store says its
// records changed, and the observer runs on the game thread with no lock of the store held. A change made on another
// thread is posted to the game thread.

#pragma once

#include "ue_wrap/core/game_thread.h"

#include <atomic>

namespace coop::moderation {

class StoreObserver {
public:
    using Fn = void (*)();

    // Any thread. Null clears it.
    void Set(Fn fn) { fn_.store(fn, std::memory_order_release); }

    // The store's own thread, after its locks are released. The object is the store's static, so a posted call finds it.
    void Tell() const {
        if (fn_.load(std::memory_order_acquire) == nullptr) return;
        if (ue_wrap::game_thread::IsGameThread())
            Run();
        else
            ue_wrap::game_thread::Post([this] { Run(); });
    }

private:
    void Run() const {
        if (const Fn fn = fn_.load(std::memory_order_acquire)) fn();
    }

    std::atomic<Fn> fn_{nullptr};
};

}  // namespace coop::moderation
