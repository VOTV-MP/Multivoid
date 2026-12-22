// coop/voice/voice_chat.h -- the voice-chat subsystem facade.
//
// Proximity voice chat, ported from Simple Voice Chat. It multiplexes over the existing coop
// session rather than opening a second port -- the way MTA's CVoiceDataPacket rides the main
// connection -- and push-to-talk defaults to 'G', since 'X' clashes with the game's own binds.
//
// Wiring (the subsystems registry shape): Install reads voice.* config, opens capture and
// playback and resets state. Tick runs the tone-mode synth, seq-stamps encoded mic frames into
// Session::SendVoiceFrame, drains the voice inbox into per-slot jitter buffers, decodes, snaps
// listener and speaker positions for the mixer, and walks the mute-key and VoiceState edges.
// The rest of the surface is the wire and teardown entries declared below.
//
// The nameplates and the Players page read PeerVoiceStateFor, the voice panel and the HUD's voice
// lines the UiSnapshot, all derived client-side from decoded frames. Game thread throughout: the
// audio threads live inside capture and playback and see only PODs.

#pragma once

#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"  // kMaxPeers
#include "coop/voice/voice_capture.h"       // Burst
#include "coop/voice/voice_playback.h"      // SlotCounts

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::voice_chat {

// The one-icon-per-surface priority enum, ported from Simple Voice Chat's render events.
// Shared by the nameplate, the voice panel and the HUD's voice lines.
enum class VoiceIcon : uint8_t {
    None = 0,
    Talking,
    Whispering,
    Disabled,      // peer turned the module off
    MicMuted,
    Radio,         // on the radio: this player's own transmission
};

struct PeerVoiceState {
    bool talking = false;
    bool whispering = false;
    bool micMuted = false;       // from VoiceState
    bool voiceDisabled = false;  // from VoiceState
};

void Install(coop::net::Session* session);
void Tick();

// Follow the seven voice rows a pane sets: once, at boot. The mode and the two device rows reopen the
// devices at the next Tick in a session; the output row switches the output there; the three slider rows apply at once.
void SubscribeRows();

// Wire ingest (display-only state).
void OnVoiceState(const coop::net::VoiceStatePayload& p, uint8_t senderSlot);

// One observer of a slot's mic state, for the open Players page; nullptr clears. Game thread, a function pointer.
// Called after a slot's muted or voice-disabled flag is written (OnVoiceState, a slot or the session leaving), when the
// local player's own mute, voice switch or open microphone changes, and from Tick when a peer's talking or whispering flag changes (a
// 250 ms clock with nothing written: a stated poll, 16 slots, only while an observer is set).
void SetMicObserver(void (*fn)(int slot));

// Host: replay known peer voice states to a late joiner.
void ReplayPeerStatesToSlot(int peerSlot);

void OnDisconnectSlot(int slot);
void OnDisconnect();

// ---- UI surface (game thread) ----
PeerVoiceState PeerVoiceStateFor(int slot);
VoiceIcon IconForSlot(int slot);   // remote-player priority chain
VoiceIcon LocalHudIcon();          // local priority chain
bool  Enabled();

// The keys the voice rows name now (voice.ptt_key, voice.radio_ptt_key, voice.whisper_key, voice.mute_key) as Windows key codes;
// 0 when none. Any thread.
int PttKey();
int RadioKey();
int WhisperKey();
int MuteKey();
// A key row's own spelling (a single letter or digit, or a virtual-key number such as 0x14) as a Windows key code; 0 when the
// text is empty. The one parser of the four rows. Any thread.
int KeyOfToken(const std::string& token);

bool  Muted();
void  SetMuted(bool m);
// Whether this process's microphone is open: false when no capture device opened, so the others hear nothing. Game thread.
bool  MicrophoneOpen();
float MicLevelDb();
float MasterVolume();
// How many times the devices were reopened since boot; any thread. The settings drill's readiness.
uint32_t Reopens();

// ---- UI snapshot (the voice panel on the render thread, the voice lines on the game thread) ----
// A POD snapshot rebuilt each game tick under a small mutex (the roster
// snapshot pattern); the mute and per-player volume setters write atomics and are safe from the render thread directly. A
// setting changes through its config row, whose subscriber applies it on the game tick (a device change reopens the devices
// there, never on the render thread).
struct UiSnapshot {
    uint8_t icons[coop::players::kMaxPeers] = {};       // VoiceIcon per slot (self = local chain)
    uint8_t localSlot = 0xFF;
    uint8_t localIcon = 0;
    uint8_t enabled = 0, started = 0, muted = 0, activationMode = 0;
    uint8_t captureOk = 0, playbackOk = 0, transmitting = 0;
    uint8_t noMicKeyHeld = 0;   // push-to-talk: a talk key is down and no microphone opened
    uint8_t throughGame = 1;   // voice.through_game as applied: voices play through the game's sound
    float   micLevelDb = -127.0f;
    float   masterVolume = 1.0f;
    float   thresholdDb = -50.0f;
    float   gainDb = 0.0f;
    float   distanceCm = 0.0f;  // the applied range (cm; 0 = unlimited): the session's, not a Resolve
    uint8_t onRadio[coop::players::kMaxPeers] = {};  // 1: another player is heard here over the radio now
};
void GetUiSnapshot(UiSnapshot& out);
// The per-player voice volume, 0..2: the ONE value the Players page's volume row reads and writes, so no view stores
// a volume of its own. "Mute for me" is the volume 0. Any thread (an atomic); it resets
// to 1 where the person leaves.
void  SetSlotVolume(int slot, float v);
float SlotVolume(int slot);

// [dev] The voice drills' seams. Game thread. DrillCountsOf: what `slot`'s decoded voice was handed on as (voice_playback).
// DrillBurst: the capture sends exactly `frames` frames as if `kind`'s key were held, then the stop marker (the test tone's
// capture); DrillBurstIdle is true once that stop marker is made.
coop::voice::SlotCounts DrillCountsOf(int slot);
void DrillBurst(int frames, coop::voice::Burst kind);
bool DrillBurstIdle();
// The devices reopen as on a machine with no microphone (true), or as they are (false).
void DrillNoMicrophone(bool on);

}  // namespace coop::voice_chat
