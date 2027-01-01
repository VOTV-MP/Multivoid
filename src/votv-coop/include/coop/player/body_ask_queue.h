// coop/player/body_ask_queue.h -- the host's queue of clients' asks that are judged from the sender's body: bounded,
// each sender on a budget, an ask held until its sender has a body here, and a slot's asks gone with its occupant.
// What a refused ask is answered is the lane's own. One queue per lane, at file scope. Game thread.

#pragma once

#include "coop/net/intent_bucket.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "ue_wrap/core/types.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop {

template <typename Payload>
class BodyAskQueue {
public:
    struct Ask {
        int slot;  // the sender's
        Payload p;
        uint64_t since;
    };
    struct Pushed {
        bool taken;  // false: past the sender's budget or the queue's room
        bool say;    // of a refused one: this sender's first in kRateSayMs
    };

    BodyAskQueue() { roster_ledger::RegisterPerSlotClear(&DropSlot, this); }
    BodyAskQueue(const BodyAskQueue&) = delete;
    BodyAskQueue& operator=(const BodyAskQueue&) = delete;

    Pushed Push(int slot, const Payload& p, const net::IntentBudget& budget) {
        const uint64_t now = NowMs();
        if (asks_.size() >= kMax || !bucket_[slot].Take(budget, now)) {
            const bool say = now >= nextSayMs_[slot];
            if (say) nextSayMs_[slot] = now + kRateSayMs;
            return {false, say};
        }
        asks_.push_back({slot, p, now});
        return {true, false};
    }

    // The queued asks to `judge` in turn. One whose sender has no body here yet waits for it, up to kBodyWaitMs: a
    // joiner's first pose follows its ready edge.
    template <typename Judge>
    void Drain(Judge&& judge) {
        if (asks_.empty()) return;
        std::vector<Ask> due;
        due.swap(asks_);
        for (const Ask& a : due) {
            ue_wrap::FVector eye{};
            RemotePlayer& rp = puppet_drive::Puppet(a.slot);
            if (!(rp.valid() && rp.TryGetEyePosition(eye)) && NowMs() - a.since < kBodyWaitMs) {
                asks_.push_back(a);
                continue;
            }
            judge(a);
        }
    }

    void Clear() { asks_.clear(); }

private:
    static constexpr size_t kMax = 64;  // asks waiting, over all senders
    static constexpr uint64_t kBodyWaitMs = 5000;
    static constexpr uint64_t kRateSayMs = 10000;

    static uint64_t NowMs() {
        using namespace std::chrono;
        return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    }

    static void DropSlot(void* self, int slot) {
        std::vector<Ask>& asks = static_cast<BodyAskQueue*>(self)->asks_;
        asks.erase(std::remove_if(asks.begin(), asks.end(), [slot](const Ask& a) { return a.slot == slot; }),
                   asks.end());
    }

    std::vector<Ask> asks_;
    roster_ledger::PerSlotState<net::IntentBucket> bucket_;
    roster_ledger::PerSlotState<uint64_t> nextSayMs_;
};

}  // namespace coop
