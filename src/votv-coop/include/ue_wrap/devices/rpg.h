#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::rpg {

bool IsLauncher(void* actor);
bool ReadRocketPose(void* rocket, FVector& position, FRotator& rotation);
bool MoveRocketCopy(void* rocket, const FVector& position, const FRotator& rotation);
bool ReadAimPoint(void* launcher, bool& visible, FVector& point);
bool PrepareAimPointMirror(void* launcher);
bool SetAimPoint(void* launcher, bool visible, const FVector& point);

}  // namespace ue_wrap::rpg
