// coop/dev/hole_drill.h -- [dev] the Hole Repair on two peers (`[dev] hole_drill=open|join|hunt`, on the host and slot 1;
// coop/world/hole_sync). The host fires the event and steps into its controller's box.
//   open  slot 1 has the host's room, device, guards and Igetis, one for each of the host's; the host goes to the Igetis,
//         and slot 1's copy plays its walk to the device; with slot 1 left there alone the event stays, and it ends for
//         both once slot 1 leaves.
//   join  the Hole is open before slot 1 is in, and its save holds the room: it has the host's parts, and no twin,
//         and the host still has its own.
//   hunt  slot 1 stands 70 m from the device: a guard is handed it, aims at it and shoots it; slot 1 has the
//         shots, and is hurt by the host's hits alone.
// The host says `rig: VERDICT hole PASS|FAIL|INVALID`. Reds: hole_red, and births_red=brings (join), mirror_brain_red
// (open). MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::hole_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::hole_drill
