// coop/player/hand_record_park.cpp -- see coop/player/hand_record_park.h.

#include "coop/player/hand_record_park.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/player/slot_count.h"
#include "coop/player/roster_ledger.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace coop::hand_record_park {
namespace {

namespace N = coop::net;

// A client's hand records the host judges: 4 at once, 2 a second. A record past it is not refused: the newest waits for
// the bucket to refill (a quick hotbar scroll ends on its final state), and a sender past it only replaces its own.
constexpr N::IntentBudget kBudget{4.0f, 2.0f};

// HOST: a client's newest record, waiting for its pacing token (raw: nothing of it is decoded before the token), and
// then, once the lane found it names a class not loaded here, for a class to load. `classLoaded` is set by the object
// index's OnClassLoaded and says one class has loaded since the last serve. `handedWoken`: the record was handed over after a
// wake, so a park of it again is the same record waiting on, not another one.
struct Parked {
    bool valid = false;
    std::vector<uint8_t> blob;
    bool waiting = false;
    bool classLoaded = false;
    bool handedWoken = false;
};
coop::roster_ledger::PerSlotState<Parked> g_parked;
coop::roster_ledger::PerSlotState<coop::net::IntentBucket> g_bucket;

coop::roster_ledger::PerSlotState<uint32_t> g_replaced;     // a parked record a newer one replaced
coop::roster_ledger::PerSlotState<uint32_t> g_parkedTotal;  // records that began to wait on a class not loaded here
coop::roster_ledger::PerSlotState<uint32_t> g_woken;        // class-loaded announces that found a record waiting
coop::roster_ledger::PerSlotState<uint32_t> g_idleServes;   // serves that left a waiting record parked
coop::roster_ledger::PerSlotState<std::wstring> g_waitSaid;  // the class the slot's last "waits for" line named
bool g_wakeOff = false;   // [dev] the park drill's red arm (hand_record_park_red): the announce is counted, no record is woken

// The object index announced a class loaded: each parked record that waits on a class is served again in its own tick. The
// callback runs in the index's drain, so it marks and does nothing else.
void OnClassLoadedEvent(void* /*ctx*/, void* /*cls*/) {
    for (uint8_t s = 1; s < coop::players::kMaxPeers; ++s) {
        if (!g_parked[s].waiting) continue;
        ++g_woken[s];
        if (!g_wakeOff) g_parked[s].classLoaded = true;
    }
}

}  // namespace

ParkCounts ParkCountsFor(uint8_t slot) {
    if (slot >= coop::players::kMaxPeers) return {};
    return {g_parkedTotal[slot], g_woken[slot], g_idleServes[slot]};
}

void Park(uint8_t slot, std::vector<uint8_t>&& blob) {
    Parked& p = g_parked[slot];
    if (p.valid) {
        const uint32_t n = ++g_replaced[slot];
        if ((n & (n - 1)) == 0)
            UE_LOGI("hand_record: slot %u's parked record replaced by a newer one (#%u)", static_cast<unsigned>(slot), n);
    }
    p = Parked{};
    p.valid = true;
    p.blob = std::move(blob);
}

void ParkWaiting(uint8_t slot, std::vector<uint8_t>&& blob, const wchar_t* cls) {
    Parked& p = g_parked[slot];
    const bool again = p.handedWoken;
    p = Parked{};
    p.valid = true;
    p.waiting = true;
    p.blob = std::move(blob);
    if (again) return;
    ++g_parkedTotal[slot];
    // Said once per slot per class: a sender that repeats a record naming the same class is no new line.
    if (g_waitSaid[slot] != cls) {
        g_waitSaid[slot] = cls;
        UE_LOGI("hand_record: slot %u's record waits for %.64ls to load", static_cast<unsigned>(slot), cls);
    }
}

bool IsParked(uint8_t slot) { return g_parked[slot].valid; }

bool TakeServable(uint8_t slot, std::vector<uint8_t>& blob) {
    Parked& p = g_parked[slot];
    if (!p.valid) return false;
    if (p.waiting) {
        if (!p.classLoaded) { ++g_idleServes[slot]; return false; }
        p.handedWoken = true;
    } else if (!g_bucket[slot].Take(kBudget, coop::net::NowMs())) {
        return false;
    }
    blob = std::move(p.blob);
    p.blob = {};
    p.valid = false;
    p.waiting = false;
    p.classLoaded = false;
    return true;
}

void ClearParked(uint8_t slot) {
    g_parked[slot] = Parked{};
    g_waitSaid[slot].clear();
}

void ResetPace(uint8_t slot) { g_bucket[slot] = coop::net::IntentBucket{}; }

void InstallPark() {
    static const bool s_wakeOff = coop::config::ResolveFlag(::coop::config_registry::rows::hand_record_park_red);   // read once: Install runs per frame
    g_wakeOff = s_wakeOff;
    // A parked record that waits on a class is woken by the index's announce; added once (a second add is a no-op).
    if (!ue_wrap::object_index::AddListener(
            ue_wrap::object_index::Listener{nullptr, nullptr, nullptr, nullptr, nullptr, &OnClassLoadedEvent, nullptr}))
        UE_LOGE("hand_record: the object index refused the class-loaded listener -- a parked record naming an unloaded class "
                "is never served");
}

}  // namespace coop::hand_record_park
