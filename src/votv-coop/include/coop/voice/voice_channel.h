// coop/voice/voice_channel.h -- a voice channel is one stream the receive side keeps and places. It is not a player's slot: a player
// has two, the mouth and a toy. The playback, the engine voice and the walls index by channel; a player's volume and everything
// said about a player go by slot.

#pragma once

#include "coop/player/slot_count.h"  // kMaxPeers

namespace coop::voice {

// The channel after the players' mouths and toys: a voice on the radio that is nobody's now (coop/voice/radio_haunt). It has no
// place in the world and no player.
inline constexpr int kGhostChannel = 2 * coop::players::kMaxPeers;
inline constexpr int kChannels = kGhostChannel + 1;

constexpr int MouthOf(int slot) { return slot; }
constexpr int ToyOf(int slot) { return coop::players::kMaxPeers + slot; }
constexpr bool InRange(int channel) { return channel >= 0 && channel < kChannels; }
// The three below are of a channel that is InRange; the ghost's is no player's, so PersonOf is not asked of it for an array by slot.
constexpr bool IsMouth(int channel) { return channel < coop::players::kMaxPeers; }
constexpr bool IsToy(int channel) { return channel >= coop::players::kMaxPeers && channel < kGhostChannel; }
constexpr int PersonOf(int channel) { return IsToy(channel) ? channel - coop::players::kMaxPeers : channel; }

static_assert(MouthOf(0) == 0 && MouthOf(coop::players::kMaxPeers - 1) == coop::players::kMaxPeers - 1);
static_assert(ToyOf(0) == coop::players::kMaxPeers && ToyOf(coop::players::kMaxPeers - 1) == kGhostChannel - 1);
static_assert(PersonOf(MouthOf(0)) == 0 && PersonOf(MouthOf(coop::players::kMaxPeers - 1)) == coop::players::kMaxPeers - 1);
static_assert(PersonOf(ToyOf(0)) == 0 && PersonOf(ToyOf(coop::players::kMaxPeers - 1)) == coop::players::kMaxPeers - 1);
static_assert(!IsToy(MouthOf(0)) && !IsToy(MouthOf(coop::players::kMaxPeers - 1)));
static_assert(IsToy(ToyOf(0)) && IsToy(ToyOf(coop::players::kMaxPeers - 1)));
static_assert(!IsMouth(kGhostChannel) && !IsToy(kGhostChannel));
static_assert(InRange(0) && InRange(kChannels - 1) && !InRange(-1) && !InRange(kChannels));

}  // namespace coop::voice
