// coop/creatures/creature_look.h -- one look of a parked family's row (npc_mirror_families.h): read from the host's
// creature as the number that crosses the wire, and written on a guest's copy from that number. Coop layer; game
// thread.

#pragma once

#include "npc_mirror_families.h"  // Look

#include <cstdint>

namespace coop::creature_look {

// The look's value on `creature`; false when it cannot be read there. Where a property sits is kept per class and
// look, so a read after every run looks no name up.
bool Read(void* creature, const coop::npc_mirror_brain::Look& look, int32_t& out);

// `value` on the copy `mirror` (the element `eid`), then the row's repaint function; false when either did not go.
bool Write(void* mirror, uint32_t eid, const coop::npc_mirror_brain::Look& look, int32_t value);

// The kept places go: a class of another world may stand where one of this world did.
void Forget();

}  // namespace coop::creature_look
