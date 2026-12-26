// coop/dev/mannequin_walker_viewers.h -- [dev] the walker drill's step 9: any player's look stops the walker.
//
// The drill (coop/dev/mannequin_walker_drill) runs it after step 4's release and before steps_b, on walker B, with three players:
// the host, the hunted client (slot 1) and an observer (slot 2, the rig's --observer). The hunted client steps into B's range
// again, the host and the observer walk beside it, and the host judges:
//   - B freezes for the observer alone, a client other than its target. Red: no_other_viewer.
//   - B stays frozen when the target turns away while the observer still looks.
//   - B stays frozen for the host alone, hunting a client, once the observer turns away.
//   - B walks again when no one looks.
// The last two stops hold past the walker's own timer_saw, which keeps it frozen after any sight. Every stop ends on an event:
// the walker stood long enough, or walked on. A bound that runs out is an INVALID. The observer stands at the KPP gate, out of
// every walker's range, until the staging, so B never takes it.

#pragma once

#include <string>

namespace coop::dev::mannequin_walker_drill::viewers {

// The host's half: `b` is walker B, whose target is the client, and `keyB` its key.
bool Host(void* b, const std::string& keyB);

// The hunted client's half.
bool Client(const std::string& keyB);

// The observer's whole run.
void RunObserver();

}  // namespace coop::dev::mannequin_walker_drill::viewers
