// coop/shots/viewer_world.h -- HOST: which world each player watches the shots from. A player that is ready in a new world
// holds none of the copies it was sent before, so a flying rocket is sent to it once more. Game thread.

#pragma once

#include <cstdint>

namespace coop::shots::viewer_world {

void NoteReady(int slot);  // `slot` is ready in a world: a new number, never 0
uint32_t Of(int slot);     // 0 while the slot is in none
void Left(int slot);
void Clear();              // the session ended; the host's own stays

}  // namespace coop::shots::viewer_world
