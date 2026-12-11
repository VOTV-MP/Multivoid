// coop/subscription/subscriber_list.h -- the one shape for "a lower layer announces an event
// and a higher layer listens". An owner declares a SubscriberList, a higher layer adds its
// function at install, and the owner calls the list where the event happens, so the lower layer
// never names the higher one. Each list's own comment names its thread, its order and its Add
// sites; this header owns only the mechanism.
//
// The contract:
//   - constant-initialized and trivially destructible: a list is a namespace-scope or `inline`
//     object with a constexpr constructor, so no static-init order exists and a call at process
//     detach finds a living object;
//   - Add is called during install only, by ONE thread per list (the boot sequence runs the
//     installs in series); a full array or a repeat is refused with a log;
//   - the count is published with release and Call reads it with acquire, so a Call that sees N
//     reads N fully written slots; it runs the subscribers in the order they were added, on the
//     caller's thread;
//   - nothing is ever removed, since every subscriber lives for the process;
//   - no replay: a subscriber that adds itself after the event fired misses it.
//
// A subscriber returns nothing. A listener that must answer the owner (a consumed flag, a value)
// is a single slot with its own comment, not a list.

#pragma once

#include <atomic>

#include "ue_wrap/core/log.h"

namespace coop::subscription {

template <class... A>
class SubscriberList {
public:
    using Fn = void (*)(A...);
    static constexpr unsigned kCapacity = 8;

    // `name` is the list's own name for the refusal log; it is a string literal.
    explicit constexpr SubscriberList(const char* name) : name_(name) {}

    // Install time, one thread per list.
    void Add(Fn fn) {
        const unsigned n = count_.load(std::memory_order_relaxed);
        for (unsigned i = 0; i < n; ++i) {
            if (fns_[i] == fn) {
                UE_LOGW("subscription: %s refused a repeated subscriber", name_);
                return;
            }
        }
        if (n >= kCapacity) {
            UE_LOGW("subscription: %s is full (%u), subscriber refused", name_, kCapacity);
            return;
        }
        fns_[n] = fn;
        count_.store(n + 1, std::memory_order_release);
    }

    // The owner's thread, in Add order.
    void Call(A... args) const {
        const unsigned n = count_.load(std::memory_order_acquire);
        for (unsigned i = 0; i < n; ++i) fns_[i](args...);
    }

private:
    Fn fns_[kCapacity] = {};
    std::atomic<unsigned> count_{0};
    const char* name_;
};

}  // namespace coop::subscription
