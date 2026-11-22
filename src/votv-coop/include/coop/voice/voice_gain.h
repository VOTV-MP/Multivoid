// coop/voice/voice_gain.h -- how loud a speaker is at a distance: the one gain function both voice paths call (the miniaudio mix of
// voice_playback and the engine voice of voice_engine_play), so the two cannot drift. Pure math, any thread, no state. The pan is the
// miniaudio path's own (the engine pans for itself).
//
// SVC's AL_LINEAR_DISTANCE falloff 1 - dist / maxDist over the session's voice.distance_cm (a whisper halves the radius), and the vertical
// fade 1 - |dz| / (range * kVerticalFadeRatio).

#pragma once

#include "coop/config/config_registry.h"

namespace coop::voice {

// The vertical fade scales with the range: 3200 cm of fade at the 4800 cm default (SVC's 32-block
// fade over its 48-block range).
constexpr float kVerticalFadeRatio = 3200.0f / 4800.0f;

// The row's default range, read where it lives.
inline float DefaultRangeCm() {
    return ::coop::config_registry::rows::voice_distance_cm.row->defF;
}

// The distance gain in 0..1 for a speaker `dist` cm from the listener and `dz` cm above or below. The range, four cases. range > 0,
// speaking: maxDist = range, the vertical fade spans range * kVerticalFadeRatio. range > 0, whispering: maxDist = range / 2 and the
// same fade (a whisper halves the reach, not the fade). range == 0 (unlimited), speaking: no attenuation and no fade. range == 0,
// whispering: as under the row's default range, so a whisper stays local on a server with global voice.
float DistanceGain(float dist, float dz, float rangeCm, bool whispering);

}  // namespace coop::voice
