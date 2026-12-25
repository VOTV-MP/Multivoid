// coop/props/part_wake.h -- a part of the base computer that wakes by itself is streamed from the host.
//
// A thing thrown at a part, or a support that leaves, wakes the host's copy with no hand, claim or row, and a guest's copy
// of a part at rest is held where it stood (coop/props/copy_lock). So the host reads its five parts, and a row follows one
// that is awake. A read, because nothing announces the wake: the engine tells of one only for a body born with that notice
// on, and the game's bodies have it off. [dev] part_wake_off: nothing is read. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::part_wake {

// HOST, per tick: every quarter second while a guest is connected, `awake` is called with each part whose body is awake
// (coop/props/prop_drive_host gives one in no hand and without a row a coasting row).
void Tick(coop::net::Session& s, void (*awake)(void* part));

}  // namespace coop::part_wake
