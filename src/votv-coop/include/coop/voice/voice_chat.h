// coop/voice/voice_chat.h -- the voice-chat subsystem facade.
//
// Proximity voice chat, ported from Simple Voice Chat. It multiplexes over the existing coop
// session rather than opening a second port -- the way MTA's CVoiceDataPacket rides the main
// connection -- and push-to-talk defaults to 'G', since 'X' clashes with the game's own binds.
//
// Wiring (the subsystems registry shape): Install reads voice.* config, opens capture and playback and resets state. Tick
// runs the tone-mode synth, seq-stamps encoded mic frames into Session::SendVoiceFrame, drains the voice inbox into
// per-channel jitter buffers, decodes, snaps listener and speaker positions for the mixer, and walks the VoiceState edges.
// The keys' presses come from coop/voice/voice_keys. The rest of the surface is the wire and teardown entries below.
//
// The nameplates and the Players page read PeerVoiceStateFor, the HUD's voice lines the answers
// beside it, all derived client-side from decoded frames. Game thread throughout: the
// audio threads live inside capture and playback and see only PODs.

#pragma once

#include "coop/net/protocol.h"
#include "coop/voice/voice_capture.h"       // Burst
#include "coop/voice/voice_playback.h"      // ChannelCounts

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::voice_chat {

// The one-icon-per-surface priority enum, ported from Simple Voice Chat's render events.
// Shared by the nameplate and the HUD's voice lines.
enum class VoiceIcon : uint8_t {
    None = 0,
    Talking,
    Whispering,
    Disabled,      // peer turned the module off
    MicMuted,
    Radio,         // on the radio
};

struct PeerVoiceState {
    bool talking = false;
    bool whispering = false;
    bool micMuted = false;       // from VoiceState
    bool voiceDisabled = false;  // from VoiceState
};

void Install(coop::net::Session* session);
void Tick();

// Follow the voice rows: once, at boot. The mode and the two device rows reopen the devices at the next Tick in a session; the
// output row switches the output there; the key, slider, range and radio reach rows apply at once. `session` is this process's one
// Session, kept from here on: a row told before the session runs reaches it too.
void SubscribeRows(coop::net::Session& session);

// Wire ingest (display-only state).
void OnVoiceState(const coop::net::VoiceStatePayload& p, uint8_t senderSlot);

// One observer of a slot's mic state, for the open Players page; nullptr clears. Game thread, a function pointer.
// Called after a slot's muted or voice-disabled flag is written (OnVoiceState, a slot or the session leaving), when the
// local player's own mute, voice switch or open microphone changes, and from Tick when a peer's talking or whispering flag changes (a
// 250 ms clock with nothing written: a stated poll, 16 slots, only while an observer is set).
void SetMicObserver(void (*fn)(int slot));

// Host: replay known peer voice states to a late joiner, and tell it whether the radios are jammed (coop/voice/jam).
void ReplayPeerStatesToSlot(int peerSlot);

void OnDisconnectSlot(int slot);
void OnDisconnect();

// ---- UI surface (game thread) ----
PeerVoiceState PeerVoiceStateFor(int slot);
VoiceIcon IconForSlot(int slot);   // remote-player priority chain
VoiceIcon LocalHudIcon();          // local priority chain
// Voice is on and its devices are open in this session.
bool  Enabled();
// Another player is heard here over the radio now; false for the own slot and with voice not started.
bool  HeardOnRadio(int slot);
// The radio key is held and nobody hears it: the radios are jammed (coop/voice/jam), or this player is in another level.
// This player then hears static. False with nobody connected.
bool  RadioJammed();
// Push-to-talk: a talk key is held and no microphone opened; false with voice not started.
bool  TalkKeyHeldWithoutMicrophone();
// The applied voice range (cm; 0 = unlimited): the session's, not a Resolve.
float RangeCm();
// voice.walls as applied: the session's, not a Resolve.
bool  Walls();
// voice.through_game as applied: voices play through the game's sound.
bool  ThroughGame();
// The echo filter cannot hear the game in this version of it (ue_wrap/engine/game_mix_tap); false until it was tried. Game thread.
bool  EchoUnavailable();

// The keys the voice rows name now (voice.ptt_key, voice.radio_ptt_key, voice.whisper_key, voice.mute_key) as Windows key codes;
// 0 when none. Any thread.
int PttKey();
int RadioKey();
int WhisperKey();
int MuteKey();

bool  Muted();
void  SetMuted(bool m);
// Whether this process's microphone is open: false when no capture device opened, so the others hear nothing. Game thread.
bool  MicrophoneOpen();
float MicLevelDb();   // the microphone's level now, as the capture measured it: the settings page's meter
float MasterVolume();
// How many times the devices were reopened since boot; any thread. The settings drill's readiness.
uint32_t Reopens();

// The per-player voice volume, 0..2: the ONE value the Players page's volume row reads and writes, so no view stores
// a volume of its own. "Mute for me" is the volume 0. Any thread (an atomic); it resets
// to 1 where the person leaves.
void  SetSlotVolume(int slot, float v);
float SlotVolume(int slot);

// [dev] The voice drills' seams. Game thread. DrillCountsOf: what the decoded voice of `slot`'s mouth was handed on as
// (voice_playback). DrillBurst: the capture sends exactly `frames` frames as if `kind`'s key were held, then the stop marker (the
// test tone's capture); DrillBurstIdle is true once that stop marker is made.
coop::voice::ChannelCounts DrillCountsOf(int slot);
// [dev] How many radio frames of `slot` were dropped here because its player and this one are in different levels.
uint64_t DrillRefusedApart(int slot);
// What `slot`'s radio voice lost on its way (voice_playback, RadioLoss).
float DrillRadioLoss(int slot);
bool DrillHushed();   // the static is out (coop/voice/radio_haunt)
// [dev] The toy voice drill's, by voice channel (coop/voice/voice_channel), mouth or toy: what was handed to the output, the
// level of its last 100 ms (0..1) and where its speaker stands (false: no place).
coop::voice::ChannelCounts DrillChannelCounts(int channel);
float DrillChannelLevel(int channel);
bool DrillChannelPlace(int channel, float (&at)[3]);
void DrillBurst(int frames, coop::voice::Burst kind);
bool DrillBurstIdle();
// The devices reopen as on a machine with no microphone (true), or as they are (false).
void DrillNoMicrophone(bool on);
// What this capture takes the server rule voice.radio_reach_all to be. The set is a peer that ignores the rule, or its way
// back to the row; the next row change sets it again.
void DrillCaptureReach(bool all);
bool DrillCaptureReaches();
// The echo and toy voice drills'. With `echo_drill` or `toy_voice_drill` on, the capture never opens a device: it takes the test
// tone, or the frames of `source` in its place; an empty one gives the tone back. The devices reopen at the next Tick, and the capture takes a
// fresh copy of `source` at each start. The record is what became of the source's frames since that start. EchoRunning: the echo
// filter is on in the open capture.
void DrillCaptureSource(std::function<void(int16_t* frame)> source);
const std::vector<coop::voice::TestFrame>& DrillCaptureRecord();
bool DrillEchoRunning();

}  // namespace coop::voice_chat
