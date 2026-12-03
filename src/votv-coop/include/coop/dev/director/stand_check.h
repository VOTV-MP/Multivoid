// coop/dev/director/stand_check.h -- whether a point is somewhere the director may put the walker with the game's own
// teleport. The test every computed teleport target of the director passes (peer_stand.h, stuck_watch.h), the one the
// bed spot (shelter_spot) and the self-teleport's landing pass: the point's NavMesh floor, on the level it was asked for,
// clear of another player's capsule when one is named, with the walker's capsule column free of anything solid. The
// answer is the capsule's centre one half-height over that floor. Dev only; game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::director {

// `want`: the point asked for; `levelZ`: the floor height it is meant to be on (a floor further than a step or a
// seated pawn's height from it is another level); `clearOf`: another player's centre the stand must stand clear of,
// or null. On true `*out` is the teleport target. On false `*why` names the first test that failed (static text).
bool CheckedStand(void* walker, const ue_wrap::FVector& want, float levelZ, const ue_wrap::FVector* clearOf,
                  ue_wrap::FVector* out, const char** why);

}  // namespace coop::director
