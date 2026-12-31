// coop/voice/radio_haunt.h -- what a walkie-talkie does now and then that nobody at the other end did. Four things, each rare, each
// chosen by the host while the server rule voice.radio_haunts is on, and told to those it is for (RadioHaunt):
//   Echo    -- a phrase a player said on the radio about an hour ago comes again out of the static, to everyone but them
//              (coop/voice/echo_store; voice.no_echo keeps a player's own out of it). The host names the phrase, each peer has it.
//   Crackle -- a creature that hunts is near a player whose walkie-talkie is on: theirs crackles before they see it.
//   Answer  -- a player speaks where only static is left, and something answers them.
//   Hush    -- the radio's static swells up and goes out at once, a little before something bad: for a minute no voice has any.
// A walkie-talkie that is off, a player in a dream, a bed or a visited map hears none of it. The choice is on the game's clock
// (coop/world/rare_roll). Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct RadioHauntPayload;
struct VoiceFramePayload;
}  // namespace coop::net

namespace coop::voice {
class Playback;
}

namespace coop::voice::radio_haunt {

enum class Kind : uint8_t { Echo = 0, Crackle = 1, Answer = 2, Hush = 3, kCount };

// Every voice tick of a session: the host's choice, and what plays on this machine into `playback`'s ghost channel.
void Tick(coop::net::Session& session, Playback& playback);

// Each radio frame as it came from `slot`, and this player's own as it is sent.
void OnFrame(int slot, const coop::net::VoiceFramePayload& f);

// The host's word, its size and fields checked by the dispatcher.
void OnHaunt(const coop::net::RadioHauntPayload& p);

void OnDisconnect();

// [dev] The host sends one now, to everyone; an echo of what `voiceSlot` said, false while no phrase of theirs is kept. What has
// played here since the start.
bool DrillSend(Kind kind, int voiceSlot);
uint32_t DrillPlayed(Kind kind);
int DrillKept(int slot);
bool DrillPlaying();

}  // namespace coop::voice::radio_haunt
