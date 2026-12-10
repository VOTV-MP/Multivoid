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

// The first of eight points on the ring of `radiusCm` about `centre`, on the bearing (`dx`,`dy`, a flat unit vector) first,
// then each way round by 45 degrees (nearest first, the far side last), that passes CheckedStand with `levelZ` and
// `clearOf`. `*why` names the last refusal, or that no NavMesh floor lay on any side. The ring both the stands beside a
// player (peer_stand.h) and the stands about a goal (stuck_watch.h) are taken on.
bool RingStand(void* walker, const ue_wrap::FVector& centre, float radiusCm, float dx, float dy, float levelZ,
               const ue_wrap::FVector* clearOf, ue_wrap::FVector* out, const char** why);

}  // namespace coop::director
