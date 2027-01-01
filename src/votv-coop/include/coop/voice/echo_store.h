// coop/voice/echo_store.h -- phrases said on the radio, kept for the one haunting that plays an old one again (coop/voice/radio_haunt).
// They stand in this process's memory as the frames that came, never on the disk and never in the log, no longer than 90 minutes and
// no longer than the session. A player who forbids it (voice.no_echo, told in RadioState) is never kept, and what stood is dropped at
// once. Every peer keeps the same phrases, named by the speaker's slot and its first frame's number, so the host can name one. Pure.

#pragma once

#include "coop/net/protocol.h"
#include "coop/net/session.h"  // kMaxPeers

#include <cstdint>
#include <vector>

namespace coop::voice {

struct Phrase {
    uint32_t firstSeq = 0;
    uint64_t atMs = 0;
    std::vector<uint8_t> bytes;      // the frames' opus, one after another
    std::vector<uint16_t> lengths;   // each frame's
};

class EchoStore {
public:
    // One frame of `slot` as it came, a stop marker too. A frame that is not the radio's ends a phrase.
    void Hear(int slot, const coop::net::VoiceFramePayload& f, uint64_t nowMs);
    // Everything of `slot` is dropped; ForgetAll at the session's end.
    void Forget(int slot);
    void ForgetAll();
    // The phrase of `slot` that began at `firstSeq`, a few lost frames allowed; null when it is not kept.
    const Phrase* Find(int slot, uint32_t firstSeq) const;
    // One of the kept phrases said between `minAgeMs` and `maxAgeMs` ago, chosen by `roll`; false when there is none.
    bool Pick(uint64_t nowMs, uint64_t minAgeMs, uint64_t maxAgeMs, uint32_t roll, int& slot, uint32_t& firstSeq) const;
    int Kept(int slot) const;

private:
    struct Voice {
        std::vector<Phrase> kept;
        Phrase now;
        bool open = false;
        uint32_t lastSeq = 0;
        uint64_t lastMs = 0;
        int64_t keptStretch = -1;
    };
    void Close(Voice& v);
    Voice voices_[coop::net::kMaxPeers];
};

bool RunEchoStoreSelftest();

}  // namespace coop::voice
