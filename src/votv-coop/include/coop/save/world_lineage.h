// coop/save/world_lineage.h -- which save file the live world stands in. The game loads a save object per world, under the
// name the game instance holds at that moment, and writes that object to files afterwards; a mod that notes the name
// only when it loads a world itself misses every world the game's own menus load. Implementation:
// src/coop/save/world_lineage.cpp.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::world_lineage {

struct State {
    std::wstring slot;    // the file the live world was loaded from, then the one it was last written to; "" = none yet
    uint32_t serial = 0;  // counts the worlds seen: one more for every new live save object; 0 = none seen
    bool ours = false;    // the world is this process's own: not a `zcoop_` slot, not a client's mirror of another's
};

// The session whose role says whether the world is a client's. Any thread, once at boot.
void Install(coop::net::Session* session);

// The live world's state, taken from the game on the call: one object compare while the world stands. With no live save
// object (a menu, a trip) the last state stands. Game thread.
const State& Observe();

// The live save object was written to `slot`. Game thread.
void NoteWritten(const std::wstring& slot);

}  // namespace coop::world_lineage
