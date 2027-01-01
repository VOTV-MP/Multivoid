// coop/voice/toy_voice_client.h -- every machine's half of the repeater toy's voice, the host's own too: the copy of
// the table, the press of this machine's player, that player's recordings (in memory only) and their playing out.
// Game thread.
#pragma once

#include "coop/net/protocol.h"

namespace coop::net { class Session; }
namespace coop::voice { class Playback; }

namespace coop::voice::toy::client {

void Install(coop::net::Session* session);  // any number of times: its watches are tried once
// The host's word on one toy (ReliableKind::ToyVoiceState), and the host's own copy of it.
void OnState(const coop::net::ToyVoiceStatePayload& state);
// A frame of this player's own voice, as the capture gave it out.
void OwnFrame(const coop::net::VoiceFramePayload& frame, Playback& playback);
// This player's own voice as the voice's tick reads it, just before.
struct OwnVoice { bool on = false, muted = false, microphoneOpen = false; };
void Tick(Playback& playback, const OwnVoice& own);
// A prop element ended on this machine (the engine's end of play, or a destroy from the wire): a press of it here
// waits no more, and on the host its entry goes.
void OnElementEnded(uint32_t eid);
void OnSessionEnd();  // the copy and every recording go, and each face a voice moved rests

}  // namespace coop::voice::toy::client
