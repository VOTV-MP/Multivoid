// coop/dev/slot_reuse_drill.h -- [dev] a kept object is told from another one born at its address in its slot.

// Row `slot_reuse_drill`, the host alone in a world. Each tick the drill makes objects nobody holds and asks the engine's own
// purge, and it keeps the last one made at each address three times: by pointer and slot index, as a ue_wrap::CachedObjRef, and
// as the actor of a registered coop::element::Element. When a new object stands at a dead one's address in its slot, all
// answers are read: the pointer and index must say "live" (the case is real: this is what a holder without the slot's serial
// believes), the CachedObjRef and the element must say "dead" and the new object must have no id. Each kept object also
// carries the prop tracker's marks (processed-Init, known-keyed, tracked key): read by the address alone (their red,
// `marks_alone`) they are the new object's; with the cure it reads unmarked and new, and the dead one's retire leaves the
// new one's marks standing. Then the row is asked to take the new object, as a re-made building piece's is: with the address
// alone compared (the red) it says it did and a message to it finds nobody, and with the cure it holds the new object live
// under its id. `rig: VERDICT slot-reuse PASS|FAIL|INVALID`,
// decided at the first such object; INVALID when none came within the bound.
// Run: `mp.py menudrill --host-world --config slot_reuse_drill=1 --verdict-tag slot-reuse`. DEV-ONLY, default off.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::slot_reuse_drill {

// On the session's gameplay tick. A latched read when the row is off. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::slot_reuse_drill
