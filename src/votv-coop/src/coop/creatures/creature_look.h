// coop/creatures/creature_look.h -- one look of a parked family's row (npc_mirror_families.h): read from the host's
// creature as the number that crosses the wire, and written on a guest's copy from that number. Coop layer; game
// thread.

#pragma once

#include "npc_mirror_families.h"  // Look

#include <cstdint>

namespace coop::creature_look {

// The look's value on `creature`; false when it cannot be read there, or names no asset of `lists` (the creature's
// class's, null when not built). Where a property sits is kept per class and look, so a read after every run looks no
// name up.
bool Read(void* creature, const coop::npc_mirror_brain::Look& look, const coop::creature_show_table::Lists* lists,
          int32_t& out);

// `value` on the copy `mirror` (the element `eid`) of `family`, then the row's repaint function; false when either did
// not go. `asset` is what an Asset look's value names in the copy's lists; other kinds take null.
bool Write(void* mirror, uint32_t eid, const coop::npc_mirror_brain::Family& family,
           const coop::npc_mirror_brain::Look& look, int32_t value, void* asset);

// The kept places go: a class of another world may stand where one of this world did.
void Forget();

}  // namespace coop::creature_look
