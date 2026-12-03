// coop/voice/repeater_voice.h -- a mic repeater's recording, playback and live stream, heard by every player at the
// repeater.
//
// 0.9.0n prop_micRepeater_C: action 5 starts (or stops) a capture of this machine's microphone into `recorded`, action 8
// plays it from the repeater after half a second, action 11 clears it, and action 13 streams the microphone live through
// `audiostream`: this machine's own audio alone. It is carried on the players' voices (coop/voice/voice_chat): a
// recording keeps its player's own outgoing frames as the clip, sent as they go (RepeaterFrame, a client's through the
// host), its start clearing every peer's clip (RepeaterCue); a play, a clear and a stream are cues, and every peer without
// its own recording plays the clip, or the streamer's live voice, from the repeater through a repeater channel of the
// mixer. A frame exists only while the voice transmits; a joiner has no clip made before it came. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct VoiceFramePayload;
struct RepeaterCuePayload;
struct RepeaterFramePayload;
}  // namespace coop::net

namespace coop::voice { class Playback; }

namespace coop::voice::repeater_voice {

void Install(coop::net::Session* session);

// From voice_chat's tick: the watches settle, the repeaters' places reach the mixer, and the clips play at their pace.
void Tick(coop::voice::Playback& playback);

// This peer's own outgoing voice frame (kept and sent while its player records on a repeater).
void OnOwnFrame(const coop::net::VoiceFramePayload& f);
// Another player's voice frame as it arrives here (fed to the repeater it streams through, if any).
void OnPeerFrame(coop::voice::Playback& playback, int slot, const coop::net::VoiceFramePayload& f);

void OnCue(int senderSlot, const coop::net::RepeaterCuePayload& p);
void OnFrame(int senderSlot, const coop::net::RepeaterFramePayload& p);

void OnDisconnect();

}  // namespace coop::voice::repeater_voice
