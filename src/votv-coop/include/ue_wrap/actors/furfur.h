// ue_wrap/actors/furfur.h -- the Furfur (wendussy_C): the demon that stalks from afar and fades once it is spotted.
//
// Its `move` (a latent loop) places it where a trace from player 0's camera is blocked and runs `appear`: shown, its
// audio and radar point on, its `vis` timeline played. Its sight test (`sens`) traces from it to player 0's camera and,
// once it is spotted there, runs `disappear`: a totem, two bones and a wendigoDreamer_C when it was on screen, then its
// `vis` runs back, and at its end the body hides (or ends, when `onetime`) and runs `move` again. Game thread.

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

// Whether its mesh draws on this machine (SetSeenHere's switch). False when it could not be read.
bool IsDrawnHere(void* actor);

// Its `vis` timeline run back from its end, as `disappear` ends: the fade, then the hide and the move at its finish.
bool Fade(void* actor);

// Its own `disappear`, run on it.
bool Vanish(void* actor);

// Its `noNeedRifle`, which a burning wend skull sets on each of its ten and the Halloween master on the one it bears.
bool NeedsNoRifle(void* actor);

// Its `onetime`, which a toilet sets on the one it bears: it ends once it has faded.
bool IsOneTime(void* actor);

// This machine's view of it: seen, its mesh draws and its audio and radar point run as its `appear` leaves them; not
// seen, its mesh is hidden, its audio stops and its radar point is off, while its body still shows to its own graph
// (its sight test, totems and move run on). For a Furfur that haunts another player. True when the mesh was set.
bool SetSeenHere(void* actor, bool seen);

// Its `appear`, run at `at` facing `yaw`: placed as its `move` places it, then shown and its `vis` played.
bool AppearAt(void* actor, const FVector& at, float yaw);

}  // namespace ue_wrap::furfur
