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
// The icon surfaces (nameplate, scoreboard, HUD) read PeerVoiceStateFor and LocalVoiceState,
// derived client-side from decoded frames. Game thread throughout: the audio threads live
// inside capture and playback and see only PODs.

#pragma once

#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"  // kMaxPeers
#include "coop/voice/voice_playback.h"      // SlotCounts

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::voice_chat {

// The one-icon-per-surface priority enum, ported from Simple Voice Chat's render events.
// Shared by the nameplate, the scoreboard and the local HUD.
enum class VoiceIcon : uint8_t {
    None = 0,
    Talking,
    Whispering,
    Disconnected,  // voice transport down (local HUD only for now)
    Disabled,      // peer turned the module off
    MicMuted,
    Radio,         // on the radio: this player's own transmission, and the HUD's radio list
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

// Host: replay known peer voice states to a late joiner.
void ReplayPeerStatesToSlot(int peerSlot);

void OnDisconnectSlot(int slot);
void OnDisconnect();

// ---- UI surface (game thread) ----
PeerVoiceState PeerVoiceStateFor(int slot);
VoiceIcon IconForSlot(int slot);   // remote-player priority chain
VoiceIcon LocalHudIcon();          // local priority chain (PTT shows no muted icon)
bool  Enabled();

// The keys the voice rows name now (voice.ptt_key, voice.radio_ptt_key, voice.whisper_key, voice.mute_key) as Windows key codes;
// 0 when none. Any thread.
int PttKey();
int RadioKey();
int WhisperKey();
int MuteKey();

bool  Muted();
void  SetMuted(bool m);
float MicLevelDb();
float MasterVolume();
// How many times the devices were reopened since boot; any thread. The settings drill's readiness.
uint32_t Reopens();
// PREVIEW of the voice panel's drag: it shows the value live; the row's subscriber is the apply.
void  SetMasterVolume(float v);

// ---- render-thread surface (scoreboard column / voice panel / HUD) ----
// A POD snapshot rebuilt each game tick under a small mutex (the roster
// snapshot pattern); the volume/gain/threshold/mute setters write atomics and
// are safe from the render thread directly. Device/mode changes need a device
// reopen -- the panel sets the row and the row's subscriber requests it; the
// next game tick performs the reopen (never the render thread).
struct UiSnapshot {
    uint8_t icons[coop::players::kMaxPeers] = {};       // VoiceIcon per slot (self = local chain)
    uint8_t localSlot = 0xFF;
    uint8_t localIcon = 0;
    uint8_t enabled = 0, started = 0, muted = 0, activationMode = 0;
    uint8_t captureOk = 0, playbackOk = 0, transmitting = 0;
    uint8_t throughGame = 1;    // voice.through_game as applied: voices play through the game's sound
    float   micLevelDb = -127.0f;
    float   masterVolume = 1.0f;
    float   thresholdDb = -50.0f;
    float   gainDb = 0.0f;
    float   distanceCm = 0.0f;  // the applied range (cm; 0 = unlimited): the session's, not a Resolve
    uint8_t onRadio[coop::players::kMaxPeers] = {};  // 1: another player is heard here over the radio now
};
void GetUiSnapshot(UiSnapshot& out);
// The per-player voice volume, 0..2: the ONE action every view of it (the scoreboard popup, the voice panel's Players pane, a later
// pause-menu list) reads and writes, so none stores a volume of its own. "Mute for me" is the volume 0. Any thread (an atomic); it resets
// to 1 where the person leaves.
void  SetSlotVolume(int slot, float v);
float SlotVolume(int slot);
// PREVIEW of the voice panel's drag (as SetMasterVolume): the row's subscriber is the apply.
void  SetThresholdDb(float db);
void  SetGainDb(float db);

// [dev] The voice engine drill's seams. Game thread. DrillCountsOf: what `slot`'s decoded voice was handed on as (voice_playback).
// DrillBurst: the capture sends exactly `frames` frames as if the push-to-talk key (the radio key, when `radio`) were held, then the stop
// marker (the test tone's capture); DrillBurstIdle is true once that stop marker is made.
coop::voice::SlotCounts DrillCountsOf(int slot);
void DrillBurst(int frames, bool radio);
bool DrillBurstIdle();

}  // namespace coop::voice_chat
