// coop/net/voice_jam.h -- the voice jam's state, one member of Session (session_voice.cpp reads it). While the host's game runs an event
// the host drops a radio frame where it can still refuse it: one a client sent, before it stores or relays it, and its own, before it is
// sent. The burst's stop marker (no voice in it) passes, so a receiver still ends the burst. `count` is the game's own activeEvents as of
// its last writer's edge (coop/voice/jam stores it on the game thread); the drops are counted on whichever thread dropped. A client never
// drops: the caller asks only on a host, since a client's own event count is not the host's. A player in another level is `away`
// (coop/voice/jam_notice sets it): the host drops the radio frames it sends and sends it none. Any thread.

#pragma once

#include "coop/net/protocol.h"
#include "coop/player/slot_mask.h"

#include <atomic>
#include <cstdint>

namespace coop::net {

class VoiceJam {
public:
    void SetCount(int32_t n) { count_.store(n, std::memory_order_relaxed); }
    int32_t Count() const { return count_.load(std::memory_order_relaxed); }
    uint32_t Dropped() const { return dropped_.load(std::memory_order_relaxed); }
    // The developer red voice_jam_drops_all: a jam drops every voice frame, not only radio.
    void SetDropsAll(bool all) { dropsAll_.store(all, std::memory_order_relaxed); }

    // The game thread alone writes the away set, so a read and a store do.
    void SetAway(int slot, bool away) {
        coop::players::SlotMask set = away_.load(std::memory_order_relaxed);
        if (away) set.Set(slot);
        else set.Clear(slot);
        away_.store(set, std::memory_order_relaxed);
    }
    void ClearAway() { away_.store({}, std::memory_order_relaxed); }
    bool Away(int slot) const { return away_.load(std::memory_order_relaxed).Has(slot); }
    // Whether `slot`, away, sent this radio frame (one with a voice in it): it is dropped, and counted with the jam's.
    bool DropsFrom(int slot, const VoiceFramePayload& frame) {
        if (frame.opusLen == 0 || (frame.flags & kVoiceFlagStop) != 0 || (frame.flags & kVoiceFlagRadio) == 0 || !Away(slot)) return false;
        dropped_.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    // The slots this frame must not reach: a radio frame, the away ones.
    coop::players::SlotMask SkipSlots(const VoiceFramePayload& frame) const {
        return (frame.flags & kVoiceFlagRadio) != 0 ? away_.load(std::memory_order_relaxed) : coop::players::SlotMask{};
    }

    // Whether the jam drops this frame (one with a voice in it, while the count is above zero); counts the drop.
    bool Drops(const VoiceFramePayload& frame) {
        if (frame.opusLen == 0 || (frame.flags & kVoiceFlagStop) != 0) return false;
        if (count_.load(std::memory_order_relaxed) <= 0) return false;
        if ((frame.flags & kVoiceFlagRadio) == 0 && !dropsAll_.load(std::memory_order_relaxed)) return false;
        dropped_.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

private:
    std::atomic<int32_t> count_{0};
    std::atomic<uint32_t> dropped_{0};
    std::atomic<bool> dropsAll_{false};
    std::atomic<coop::players::SlotMask> away_{};
};

}  // namespace coop::net
