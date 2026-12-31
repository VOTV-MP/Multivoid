// coop/creatures/npc_mirror_pace.h -- CLIENT: how often a creature's copy is moved in the engine.
//
// Moving a creature costs the engine about 100-150 us however it is called, so a horde far off took as much of a frame as
// one at the player's feet. A copy within kNearCm of this machine's view is moved every frame, one within kFarCm every 2nd,
// one past it every 4th, spread by id so they do not share a frame. It is the view and not the body that counts, whatever
// the player looks through, and a zoom brings a copy as near as it makes it look. The interpolation still advances every frame, so
// the move a frame skips is in the next one, and a creature that stopped is moved to its last place. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::npc_mirror_pace {

inline constexpr float kNearCm = 5000.f;
inline constexpr float kFarCm  = 10000.f;

// Once a frame, before the frame's Due calls: the frame's number and this machine's view.
void BeginFrame();

// Whether the copy `id`, heading to `target`, is moved this frame. Always, while the view is unknown.
bool Due(uint32_t id, const ue_wrap::FVector& target);

// Once a frame, after them: the drill's clock of what the copies took.
void EndFrame();

// The drill's: the frames one copy was offered and moved on since Watch named it, and the time every copy took in them.
struct Counts { uint32_t offered = 0, due = 0; uint64_t copiesUs = 0; };
void Watch(uint32_t id);
Counts Watched();

}  // namespace coop::npc_mirror_pace
