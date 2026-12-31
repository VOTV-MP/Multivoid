// coop/shots/shot_show_rpg.h -- the RPG half of the show lane (shot_show.h): the cue records a rocket's copy is made from,
// and the copy's place at each sampled pose. The copies are
// coop/shots/shot_copies.h's. Game thread.

#pragma once

#include "coop/net/protocol.h"
#include "coop/net/stream_slot.h"

namespace coop::shots::show::rpg_cues {

// Retained independently of the copy actor, including when its spawn fails.
struct Record {
    net::ShotCuePayload cue{};
    net::SeqLatch sample;
    uint64_t seenMs = 0;
    uint64_t retryAtMs = 0;  // a pose's copy failed (spawn, move or turn-off): no new copy before this
    bool spent = false;
};

Record* Find(uint8_t shooter, uint16_t seq, uint64_t now);
Record* Remember(const net::ShotCuePayload& cue, uint64_t now);
void Clear(int shooter);
void ClearAll();

}  // namespace coop::shots::show::rpg_cues

namespace coop::shots::show {

// An RPG cue (Play's RPG branch): its record is kept, a spawning cue makes the copy, a replay places it, SPENT ends it.
bool PlayRpg(const net::ShotCuePayload& p);

}  // namespace coop::shots::show
