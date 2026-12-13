#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::fun_gun {

bool ReadGunView(void* gun, FVector& location, FRotator& rotation);
bool ReadEyeView(void* actor, FVector& location, FRotator& rotation);
bool ReadMuzzleView(void* gun, FVector& location, FRotator& rotation);
void* MuzzleComponent(void* gun);
bool PlayBeam(void* gun, const float origin[3], const float dir[3]);

}  // namespace ue_wrap::fun_gun
