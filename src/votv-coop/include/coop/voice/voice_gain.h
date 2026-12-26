// coop/voice/voice_gain.h -- how a speaker's place sounds: the loudness at a distance, the side it comes from and what a wall takes
// away. Both voice paths call these (the miniaudio mix of voice_playback and the engine voice of voice_engine_play), so the two cannot
// drift; the pan is the miniaudio path's own, since the engine pans for itself. Pure math, any thread, no state but WallFilter's.

#pragma once

#include "coop/config/config_registry.h"

namespace coop::voice {

// A voice leaves the middle of the head only on the way out of this: a speaker half a metre away must not jump between the ears
// as either player turns. It is about the side alone; the loudness does not know it.
constexpr float kNearFieldCm = 150.0f;

// The vertical fade scales with the range: 3200 cm of fade at the 4800 cm default.
constexpr float kVerticalFadeRatio = 3200.0f / 4800.0f;

// The row's default range, read where it lives.
inline float DefaultRangeCm() {
    return ::coop::config_registry::rows::voice_distance_cm.row->defF;
}

// Whether a voice has a distance at all: at an unlimited range (0) only a whisper does, as under the row's default range, so a
// whisper stays local on a server with global voice.
inline bool HasReach(float rangeCm, bool whispering) { return rangeCm > 0.0f || whispering; }

// The distance gain in 0..1 for a speaker `dist` cm from the listener and `dz` cm above or below: linear, down to 0 at the range.
// A whisper halves the range. 1 without a reach. With `walls` off the gain also fades with the height alone, over
// kVerticalFadeRatio of the range (the whole span for a whisper too); with the walls on a floor is a wall, so that fade is left out.
float DistanceGain(float dist, float dz, float rangeCm, bool whispering, bool walls);

// What the engine voice takes on top of the distance gain within kNearFieldCm. The engine takes the side off a near source by turning
// it down in each ear, up to 3 dB straight ahead in stereo; the miniaudio path's PanGains loses nothing there. 1 outside.
float NearFieldMakeup(float dist);

// The stereo gains of a speaker at (dx, dy, dz) from the listener, whose view has the yaw `yawRad` (UE: yaw 0 = +X, right = +Y). The
// side is the sine of the bearing, so straight ahead and straight behind are both the middle and nothing jumps between them.
void PanGains(float dx, float dy, float dz, float yawRad, float& left, float& right);

// What an obstruction does (coop/voice/voice_walls: 0 = open, 1 = one wall, 2 = several or a thick one): the loudness left, and the
// frequency above which the voice is taken away.
float WallGain(float obstruction);
float WallCutoffHz(float obstruction);

// The low-pass of a voice behind a wall: 12 dB per octave at 48 kHz, its cutoff gliding to each block's target, so a speaker who
// steps out of a doorway opens up without a click. One per speaker, on the thread that plays it.
class WallFilter {
public:
    void Reset();
    void Process(float* samples, int count, float cutoffHz);

private:
    float cutoff_ = 0.0f;  // 0 = not started: the first block takes its target at once
    float ic1_ = 0.0f, ic2_ = 0.0f;
};

}  // namespace coop::voice
