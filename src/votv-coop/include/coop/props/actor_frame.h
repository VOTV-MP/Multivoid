// coop/props/actor_frame.h -- a place in an actor's own frame, so a lane can name where on a prop something sits: the
// prop's pose agrees on every peer, a world place read at another moment may not. Rotation only (no scale). Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::actor_frame {

// `world` in `actor`'s frame; false when its pose cannot be read.
bool ToLocal(void* actor, const ue_wrap::FVector& world, float (&rel)[3]);

// The world place of `rel` in `actor`'s frame; false when its pose cannot be read.
bool ToWorld(void* actor, const float (&rel)[3], ue_wrap::FVector& world);

}  // namespace coop::actor_frame
