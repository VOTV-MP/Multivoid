// coop/voice/voice_walls.h -- what stands between the listener and each speaker, kept per speaker: wall_paths' geometry over the
// engine's Visibility trace, asked ten times a second while the speaker is heard and eased between answers. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::voice::walls {

// The obstruction of `slot`'s voice now (wall_paths.h: 0 open, 1 a wall, 2 several). `ignore` are the actors that are not in the way:
// the speaker's body, what either player drives or holds. `listener` is the local player's actor, which never is. A trace that cannot
// run counts as clear. The first answer after a silence is taken at once, so a voice never opens loud behind a wall.
float Update(int slot, void* listener, const ue_wrap::FVector& ear, const ue_wrap::FVector& mouth, void* const* ignore, int ignoreCount);

// The speaker left, or walls are off: the next Update starts fresh.
void Reset(int slot);

}  // namespace coop::voice::walls
