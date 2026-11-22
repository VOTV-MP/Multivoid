// coop/voice/voice_gain.cpp -- see coop/voice/voice_gain.h.

#include "coop/voice/voice_gain.h"

#include <cmath>

namespace coop::voice {

float DistanceGain(float dist, float dz, float rangeCm, bool whispering) {
    if (!(rangeCm > 0.0f || whispering)) return 1.0f;
    const float base = rangeCm > 0.0f ? rangeCm : DefaultRangeCm();
    const float maxDist = whispering ? base * 0.5f : base;
    float att = 1.0f - dist / maxDist;
    if (att < 0) att = 0;
    if (att > 1) att = 1;
    float vfade = 1.0f - std::fabs(dz) / (base * kVerticalFadeRatio);
    if (vfade < 0) vfade = 0;
    return att * vfade;
}

}  // namespace coop::voice
