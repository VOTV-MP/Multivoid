// coop/dev/hole_drill.h -- [dev] the Hole Repair (coop/world/hole_sync; `[dev] hole_drill`, the host and slot 1, `two` with
// slot 2 too). The host fires the event and goes into its controller's box.
//   open  slot 1 has the host's room, device, guards, Igetis and grates, one for each; the host goes to the Igetis, slot 1's
//         copy walks to the device; with slot 1 left alone there the event stays, and ends once it leaves.
//   join  the Hole is open before slot 1 is in: it has the host's parts and no twin; sent into the box of the controller its
//         save brought, it still has; the host keeps its own.
//   hunt  slot 1 stands 70 m from the device: a guard is handed it, aims at it and shoots it; slot 1 has the shots, and is
//         hurt by the host's hits alone. First, who a shot strikes is asked of four lines of bodies.
//   walk  the host is at the Igetis while slot 1 loads, its walk slowed until slot 1 is in: slot 1's copy walks on with it.
//   plain one player and no session: whether the game alone finds the grate and the fence it looks for.
//   hide  the guard that takes slot 1 is left alone and stopped, so it measures the sight and not the chase; slot 1 is sent
//         behind a wall, still in that guard's sense but for it, and the guard lets go.
//   two   slots 1 and 2 are hunted and struck at once, each by its own hits; the three in the bottom room see each other.
// The host says `rig: VERDICT hole PASS|FAIL|INVALID`. Reds: hole_red (`two`: stand, strike, sense), births_red=brings
// (join), mirror_brain_red (open). A guest behind the host on a line is not staged: `hunt` asks lines. MUTATES. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::hole_drill {

void Tick(coop::net::Session* session);
void TickAlone();   // the arm `plain`, with no session

}  // namespace coop::dev::hole_drill
