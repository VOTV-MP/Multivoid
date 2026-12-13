#pragma once

#include "ue_wrap/core/types.h"

namespace coop::shots {

bool ReadView(void* gun, ue_wrap::FVector& origin, ue_wrap::FVector& dir);
ue_wrap::FRotator FacingOf(const ue_wrap::FVector& dir);
inline ue_wrap::FRotator FacingOf(const float dir[3]) { return FacingOf(ue_wrap::FVector{dir[0], dir[1], dir[2]}); }

}  // namespace coop::shots
