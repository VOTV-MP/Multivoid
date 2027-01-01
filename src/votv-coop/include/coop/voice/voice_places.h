// coop/voice/voice_places.h -- where voices are heard from: the listener's ears, each speaker's place and what stands between
// them, handed to voice_playback. Game thread only.

#pragma once

#include "coop/voice/voice_channel.h"

#include <cstdint>

namespace coop::voice {

class Playback;

namespace places {

// Where the listener and the speakers are and what stands between them. A voice channel that is heard now (`speaks`, or it still
// plays) is placed at every tick, since a speaker who walks past at arm's length crosses from ear to ear in a few of them; the rest
// are not placed at all: their first frame is, before it is decoded. An ear that did not read keeps its last place, and so does a
// head. A mouth is placed at its puppet's head, a toy channel at its toy. `loopback`: the local player's own voice is played
// back, from the ears.
void Place(Playback& playback, const bool (&speaks)[kChannels], uint8_t localSlot, bool loopback);

}  // namespace places
}  // namespace coop::voice
