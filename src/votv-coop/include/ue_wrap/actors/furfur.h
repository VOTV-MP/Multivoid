// ue_wrap/actors/furfur.h -- the Furfur (wendussy_C): the demon that peeks from cover and fades once the cover is gone.
//
// Its `move` (a latent loop) places it round player 0's camera where wood, concrete or glass stands between them and
// runs `appear`: shown, its audio and radar point on, its `vis` timeline played. Its sight test (`sens`) keeps it while
// wood or concrete stands between it and that camera, and the camera is far or it was just rendered, until `timer`
// reaches `maxTimer`; else it runs `disappear`: a totem and two bones, a wendigoDreamer_C too when it was just
// rendered, then `vis` runs back, and at its end the body hides (or ends, when `onetime`) and runs `move` again. Its
// mesh draws for its owner alone, which BeginPlay makes this machine's player. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::furfur {

// The class, once loaded. False until then.
bool EnsureResolved();

bool IsFurfur(void* obj);

// AActor::WasRecentlyRendered(0.1), the test its `disappear` makes for the dreamer. False when it could not be read.
bool WasSeen(void* actor);

// Its bHidden: true while it is away between sightings. False when it could not be read.
bool IsHidden(void* actor);

// Its `vis` timeline run back from its end, as `disappear` ends: the fade, then the hide and the move at its finish.
bool Fade(void* actor);

// Its own `disappear`, run on it.
bool Vanish(void* actor);

// Its `noNeedRifle`, which a burning wend skull sets on each of its ten and the Halloween master on the one it bears.
bool NeedsNoRifle(void* actor);

// Its `onetime`, which a toilet sets on the one it bears: it ends once it has faded.
bool IsOneTime(void* actor);
bool SetOneTime(void* actor);

// Makes `player` its owner, the one its owner-only mesh draws for.
bool ShowTo(void* actor, void* player);

// Its `appear`, run at `at` facing `yaw`: placed as its `move` places it, then shown and its `vis` played.
bool AppearAt(void* actor, const FVector& at, float yaw);

// Its `timer` set to its `maxTimer`, so its own sight test ends the showing at its next pass.
bool EndShowing(void* actor);

// The world location of its `seebox`, the box its sight test traces from.
bool ViewPoint(void* actor, FVector& out);

// Its mesh's animation instance, which turns its head; null when there is none.
void* AnimOf(void* actor);

// Its event graph, ExecuteUbergraph_wendussy, which every latent step of its runs through; null until the class is in.
void* Graph(void* actor);

// For a drill's fixture: its `chance` and `delay` (what its `move` rolls and waits) and its `maxTimer`.
bool Tune(void* actor, float chance, float delay, float maxTimer);

// Its `radius`: X the distance its `move` keeps and past which its sight test keeps it, Y the farthest it is placed.
bool Radius(void* actor, FVector& out);
bool SetRadius(void* actor, const FVector& radius);

// The `lookAt` point its animation instance turns its head to.
bool AnimLookAt(void* actor, FVector& out);

}  // namespace ue_wrap::furfur
