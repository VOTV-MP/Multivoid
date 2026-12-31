// coop/voice/voice_places.h -- where voices are heard from: the listener's ears, each speaker's place and what stands between
// them, handed to voice_playback. Game thread only.

#pragma once

#include "coop/player/slot_count.h"  // kMaxPeers

#include <cstdint>

namespace coop::voice {

class Playback;

namespace places {

// Where the listener and the speakers are and what stands between them. A slot that is heard now (`speaks`, or its voice still plays)
// is placed at every tick, since a speaker who walks past at arm's length crosses from ear to ear in a few of them; the rest are not
// placed at all: their first frame is, before it is decoded. An ear that did not read keeps its last place, and so does a head.
// `loopback`: the local player's own voice is played back, from the ears.
void Place(Playback& playback, const bool (&speaks)[coop::players::kMaxPeers], uint8_t localSlot, bool loopback);

}  // namespace places
}  // namespace coop::voice
