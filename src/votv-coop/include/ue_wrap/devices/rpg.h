#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::rpg {

bool IsLauncher(void* actor);
void* AimParticle(void* launcher);
enum class RocketPoseRead { Unavailable, PositionOnly, Complete };
RocketPoseRead ReadRocketPose(void* rocket, FVector& position, FRotator& rotation);
bool MoveRocketCopy(void* rocket, const FVector& position, const FRotator& rotation);
bool ReadAimPoint(void* launcher, bool& visible, FVector& point);
bool PrepareAimPointMirror(void* launcher);
bool SetAimPoint(void* launcher, bool visible, const FVector* point = nullptr);
// [dev] The hardening drill's aim_flags red: SetAimPoint makes no Activate call, as if that call were reverted.
void SkipActivateForDrill(bool on);

}  // namespace ue_wrap::rpg
