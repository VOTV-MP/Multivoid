// coop/voice/voice_engine_play.h -- a remote speaker's voice played by the engine's own audio (the voice.through_game setting), beside
// voice_playback's miniaudio mix. Per voice channel (coop/voice/voice_channel), per TALK SPURT: a streaming sound wave (48 kHz mono
// Float32, pinned) and an audio component, attached to the speaker's puppet (its mesh, the `head` bone) with the engine's panning on
// and its distance term off, or a 2D one for a speaker with no puppet. A toy channel attaches to its toy's root and opens no spurt with
// no toy standing. The camcorder records the master submix, so these voices too, and not the miniaudio mix, outside the game's.
//
// A spurt opens on the first decoded frame that is not silence and ends on 300 ms of silent frames, 300 ms with no frame (checked after
// the tick's drain, so a late tick cannot end a live burst), the stop frame, its puppet's end (or birth: the next spurt opens attached)
// or 60 s of sound (a wave keeps all it is fed; the next frame opens a new one). The first 5 frames are held and appended together (the
// 100 ms prime that absorbs network jitter), later ones as decoded. An ended spurt's wave stops its sound once it has played all it was
// fed (SetStopSoundOnPlaybackFinish; a dry streaming wave otherwise waits), the component destroys itself, the wave is then released.
// The gain and the walls' low-pass (over the samples, before they are appended) are ours, the panning the engine's. The volume is
// voice_gain's distance and wall loss times the master and per-player volume, never below 0.001 (the engine culls at exactly zero for
// good), polled each tick a spurt plays and set when it moved by 0.002. A component the engine destroyed mid-spurt is not remade: the
// spurt runs on silently to its end. Game thread only.

#pragma once

#include "coop/voice/voice_channel.h"

#include <cstdint>

namespace coop::voice {

class Playback;

namespace engine_play {

// A spurt has one MODE, fixed when it opens by its first frame's flag: positional, as above, or radio (kVoiceFlagRadio): a 2D component
// at the 2D gain (the master and per-player volumes, no distance and no pan), its samples run through the radio's sound
// (coop/voice/radio_fx) before they are appended, with a state per channel. A non-silent frame of the other mode ends the spurt and opens
// one in its mode; the puppet's birth or end does not end a radio spurt, which has none to attach to.
//
// A voice channel's decoded mono 48 kHz speech, `count` samples, in decode order (voice_playback's PushPcm); `playback` supplies the
// gain, `flags` is the frame's (kVoiceFlag*): its radio bit is the spurt's mode.
void Feed(const Playback& playback, int channel, const int16_t* samples, int count, uint8_t flags);

// The stop frame of a voice's burst: its spurt ends now.
void OnStop(int channel);

// Every tick, after the tick's frames are drained and decoded: spurt ends, puppet liveness, the gain, drained components' stops.
void Tick(const Playback& playback);

// A channel's open spurt ends at once (its component stopped, its wave released), as the whole set does: the setting changed, voice
// stopped, the speaker left.
void EndChannel(int channel);
void EndAll();

// What a channel's engine voice has done: for the voice engine drill and the log. `framesFirstMs` is the clock (QPC, ms) of the open
// spurt's, or the last one's, first decoded frame.
struct ChannelStatus {
    bool     open = false;
    bool     attached = false;       // the open spurt's component is on a puppet (false: 2D)
    bool     componentAlive = false;
    bool     radioSpurt = false;     // the open spurt, or the last one, is in radio mode
    uint32_t spurtsOpened = 0;
    uint32_t spurtsClosed = 0;
    uint64_t framesAppended = 0;     // 20 ms frames appended to a wave, over the session
    uint64_t radioFrames = 0;        // of them, appended by radio spurts
    uint64_t spurtFrames = 0;        // of them, in the open spurt, or the last one
    double   firstFrameMs = 0;
    float    gain = 0.f;             // the volume multiplier last set
};
ChannelStatus StatusOf(int channel);

}  // namespace engine_play
}  // namespace coop::voice
