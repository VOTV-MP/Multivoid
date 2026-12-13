#pragma once

#include "coop/net/protocol.h"
#include "coop/net/stream_slot.h"

namespace coop::shots::show::rpg_cues {

// Retained independently of the copy actor, including when its spawn fails.
struct Record {
    net::ShotCuePayload cue{};
    net::SeqLatch sample;
    uint64_t seenMs = 0;
    bool spent = false;
};

Record* Find(uint8_t shooter, uint16_t seq, uint64_t now);
Record* Remember(const net::ShotCuePayload& cue, uint64_t now);
void Clear(int shooter);
void ClearAll();

}  // namespace coop::shots::show::rpg_cues
