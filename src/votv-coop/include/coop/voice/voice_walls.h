// coop/voice/voice_walls.h -- what stands between the listener and each speaker, kept per speaker: wall_paths' geometry over the
// engine's Visibility trace, eased between answers. A speaker is asked about at most ten times a second, and one speaker a tick at
// most, so a tick traces 26 lines at most however many speak. It is a poll because nothing announces a player moving behind a wall.
// Game thread only.

#pragma once

#include "coop/player/slot_count.h"  // kMaxPeers
#include "ue_wrap/core/types.h"

namespace coop::voice::walls {

// The one trace a voice's walls are made of: whether something stands on the line from `from` to `to`, and where it is first met.
// `ignore` are the actors that are not in the way: the speaker's body, what either player drives or holds. `listener` is the local
// player's actor, which never is. A trace that cannot run counts as clear.
bool Blocked(void* listener, const ue_wrap::FVector& from, const ue_wrap::FVector& to, void* const* ignore, int ignoreCount,
             ue_wrap::FVector& at);

// What stands between `ear` and `mouth` now (wall_paths.h: 0 open, 1 a wall, 2 several), traced at once.
float Ask(void* listener, const ue_wrap::FVector& ear, const ue_wrap::FVector& mouth, void* const* ignore, int ignoreCount);

// The obstruction of `slot`'s voice now, eased toward the last answer. With `mayAsk` it is asked anew first (Ask); without it nothing
// is traced. The first answer after a silence is taken at once; a voice that still waits for its turn is open (0).
float Update(int slot, void* listener, const ue_wrap::FVector& ear, const ue_wrap::FVector& mouth, void* const* ignore, int ignoreCount,
             bool mayAsk);

// Whose turn it is among the `heard` slots, or -1 when none is due: a slot never asked first, else the one unasked the longest of
// those last asked a tenth of a second ago or more; ties go to the lower slot.
int Due(const bool (&heard)[coop::players::kMaxPeers]);

// The speaker left, or walls are off: the next Update starts fresh.
void Reset(int slot);

}  // namespace coop::voice::walls
