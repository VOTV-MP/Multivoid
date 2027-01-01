// ue_wrap/engine/camera_shake.h -- the engine's world camera shake, as a Blueprint's PlayWorldCameraShake node makes it.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::engine {

// UGameplayStatics::PlayWorldCameraShake: every local camera within `outerRadius` of `epicenter` shakes, fully within
// `innerRadius`, with the shake not turned towards the epicenter. False when the call did not run. Game thread.
bool PlayWorldCameraShake(void* worldContext, void* shakeClass, const FVector& epicenter, float innerRadius,
                          float outerRadius, float falloff);

}  // namespace ue_wrap::engine
