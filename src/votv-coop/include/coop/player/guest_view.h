// coop/player/guest_view.h -- whether a guest looks toward a place, judged on this machine from the guest's puppet.
//
// The eye is the puppet's (RemotePlayer::TryGetEyePosition), the aim the newest the stream carried
// (GetLatestAimDirection), and the bound the facing one a swing is judged by (hit_judge::kFacingCosine, a half-angle of
// 60 degrees). Nothing is traced: what stands between the eye and the place is not asked.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::guest_view {

// Whether `slot`'s puppet looks toward `at` from no farther than `maxCm`. False for a slot with no puppet, for a puppet
// with no pose or no readable eye, and for a NaN. Game thread.
bool SlotLooksToward(int slot, const ue_wrap::FVector& at, float maxCm);

}  // namespace coop::guest_view
