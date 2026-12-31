// coop/shots/shot_show_rpg.h -- the RPG half of the show lane (shot_show.h): the cue records a rocket's copy is made from,
// and the copy's place at each sampled pose. shot_show.cpp holds the copies; this half reaches them through `copies`.
// Game thread.

#pragma once

#include "coop/net/protocol.h"
#include "coop/net/stream_slot.h"

namespace coop::shots {
struct Row;
}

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

// What shot_show.cpp lends the RPG half.
namespace coop::shots::show::copies {

extern const char* const kWhyGone;
extern const char* const kWhyEnd;

bool KinematicOff();
// The copy's tick, physics and collision off; the step that did not take, or null.
const char* TurnOff(void* actor);
// A copy not made: counted, said for the first lines. Returns false.
bool Failed(const net::ShotCuePayload& p, const wchar_t* name, const char* step);
bool Spawn(const net::ShotCuePayload& p, const Row& row);
// The slot's RPG copy of `seq`; `held` says whether a copy is held for it at all (its actor may be gone).
void* RpgActor(uint8_t slot, uint16_t seq, bool* held = nullptr);
void Posed(uint8_t slot, uint16_t seq);  // a pose or a replay came for that copy
void EndRpg(uint8_t slot, uint16_t seq, const char* why);
void EndRpgOf(int slot, const char* why);
bool EndBySpent(uint8_t slot, uint16_t seq);

}  // namespace coop::shots::show::copies
