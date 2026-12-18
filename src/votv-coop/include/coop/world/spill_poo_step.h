// coop/world/spill_poo_step.h -- the watch on a poo's step, the spill lane's way to tell a client's own step from an
// impact. See coop/world/spill_sync.h.
//
// prop_poo_C.steppedOn leaves a splat where the stepping player stands. On a client the splat of this player's own step is
// this player's to tell the host; the splat of an impact is the host's, and the client's own copy's goes. The watch marks the
// body's scope when the stepper is this player, which the script gate unwinds on every path out of the body.

#pragma once

#include <atomic>

namespace coop::spill_sync {

// Registers the watch once (never on the red arm poo_step_watch_off) and says once whether it was taken. `host` is the
// lane's role flag, read at each step: only a client marks one. Game thread, from the lane's Install.
void InstallPooStepWatch(const std::atomic<bool>& host);

// Whether this client's own player's step on a poo is running now. A field read of the gate's scope word; safe inside a
// FinishSpawningActor callback.
bool InOwnPooStep();

}  // namespace coop::spill_sync
