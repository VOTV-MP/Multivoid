// coop/dev/super_physgun_drill.h -- [dev] a super physgun outside Sandbox (the super_physgun_drill row, on the host and
// slot 1). SLOT 1 makes one beside itself 10 s into its world; the HOST makes its own 25 s after slot 1's is ready.
// `rig: VERDICT superphys`, said by each about its own machine: PASS when, 5 s on, the gun's End was refused, no super
// physgun lives and the game still runs; FAIL when an End's body ran (it calls itself without end, then closes the game:
// the drill says so and cuts it, and the process ends) or a gun still lives. A Sandbox world, or a gun that was not made
// or never asked for the End, is INVALID. Red: super_physgun_guard_off.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::super_physgun_drill {

// Game thread, once per pump tick; a single latched read when off.
void Tick(coop::net::Session* session);

// Back to the first step.
void OnDisconnect();

}  // namespace coop::dev::super_physgun_drill
