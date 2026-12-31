// coop/net/radio_relay.h -- what the host does to a radio frame it relays, one member of Session (session_voice.cpp asks it once of
// each frame). With the server rule voice.radio_reach_all off it clears the radio flag, so the frame is a normal voice and carries
// as far as the voice range. Then, while the host's game runs an event, a frame still on the radio is dropped: one a client sent,
// before it is stored or relayed, and the host's own, before it is sent. The burst's stop marker (no voice in it) passes untouched,
// so a receiver still ends the burst. While the radio is a walkie-talkie, always on the air
// (coop/voice/walkie), such a frame loses its flag instead: the voice is still heard beside the speaker. `count` is the game's own activeEvents as of its last writer's edge (coop/voice/jam stores it
// on the game thread); the drops and the cleared flags are counted on whichever thread asked. A client never asks: the caller asks
// only on a host, since the rule and the event count are the host's. Any thread.

#pragma once

#include "coop/net/protocol.h"

#include <atomic>
#include <cstdint>

namespace coop::net {

class RadioRelay {
public:
    // What Take did with a frame the host is to relay or send.
    enum class Pass : uint8_t {
        AsSent,   // the frame is as it came
        Cleared,  // its radio flag was cleared: it goes on as a normal voice
        Drop,     // the jam's: neither stored nor relayed
    };

    // The server rule voice.radio_reach_all as the host applies it (coop/voice/voice_chat writes it); true until then.
    void SetReachAll(bool all) { reachAll_.store(all, std::memory_order_relaxed); }
    uint32_t Unflagged() const { return unflagged_.load(std::memory_order_relaxed); }  // radio flags cleared
    void SetCount(int32_t n) { count_.store(n, std::memory_order_relaxed); }
    // An event of the game's runs: nobody hears a radio. Any thread.
    bool Jammed() const { return count_.load(std::memory_order_relaxed) > 0; }
    // The radio is a walkie-talkie (server rule voice.radio_walkie): a jam clears the flag, and drops nothing.
    void SetJamClears(bool clears) { jamClears_.store(clears, std::memory_order_relaxed); }
    int32_t Count() const { return count_.load(std::memory_order_relaxed); }
    uint32_t Dropped() const { return dropped_.load(std::memory_order_relaxed); }
    // The developer red voice_jam_drops_all: a jam drops every voice frame, not only radio.
    void SetDropsAll(bool all) { dropsAll_.store(all, std::memory_order_relaxed); }
    // The developer red radio_rule_red=keep: the mark the rule refuses is left on the frame.
    void SetKeepsFlag(bool keep) { keepsFlag_.store(keep, std::memory_order_relaxed); }

    // Both precedents choose a voice's listeners on the server (reference/source-sdk-2013/src/game/shared/voice_gamemgr.cpp:200-237,
    // sv_alltalk in the per-listener mask; reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:3934, the list
    // setPlayerVoiceBroadcastTo sets). Ours leaves the distance to the listener, as for every voice of this mod.
    Pass Take(VoiceFramePayload& frame) {
        if (frame.opusLen == 0) return Pass::AsSent;  // the stop marker: the flag alone, with audio, is no marker
        bool cleared = false;
        const bool refused = !reachAll_.load(std::memory_order_relaxed) && !keepsFlag_.load(std::memory_order_relaxed);
        const bool jammed = jamClears_.load(std::memory_order_relaxed) && count_.load(std::memory_order_relaxed) > 0;
        if ((refused || jammed) && (frame.flags & kVoiceFlagRadio) != 0) {
            frame.flags = static_cast<uint8_t>(frame.flags & ~kVoiceFlagRadio);
            unflagged_.fetch_add(1, std::memory_order_relaxed);
            cleared = true;
        }
        if (Jams(frame)) {
            dropped_.fetch_add(1, std::memory_order_relaxed);
            return Pass::Drop;
        }
        return cleared ? Pass::Cleared : Pass::AsSent;
    }

private:
    // Whether the jam drops this frame (one with a voice in it): while the count is above zero, a frame on the radio.
    bool Jams(const VoiceFramePayload& frame) const {
        if (count_.load(std::memory_order_relaxed) <= 0) return false;
        return (frame.flags & kVoiceFlagRadio) != 0 || dropsAll_.load(std::memory_order_relaxed);
    }

    std::atomic<bool> reachAll_{true};
    std::atomic<bool> keepsFlag_{false};
    std::atomic<bool> jamClears_{false};
    std::atomic<uint32_t> unflagged_{0};
    std::atomic<int32_t> count_{0};
    std::atomic<uint32_t> dropped_{0};
    std::atomic<bool> dropsAll_{false};
};

// The table of Take on an object of its own (the flag, the stop marker, a whisper, the jam, the counts). Once per process, at
// boot; true when every line holds.
bool RunRadioRelaySelftest();

}  // namespace coop::net
