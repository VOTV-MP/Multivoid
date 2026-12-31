// coop/session/devices_subsystems.h -- the base's devices' slice of the sync-module fan-out.
//
// The per-tick calls of the PC, the signal catcher, the disc crate, the containers' contents and view, the desk, the
// oven, the email and signal libraries, the meadow database and the refiner, in the order they ran in TickGameplay.
// subsystems.cpp calls each entry from the place its own list held them, so the order across the whole fan-out is the
// one it always had.

#pragma once

namespace coop::net { class Session; }

namespace coop::subsystems::devices {

// Installs the PC's lanes: its tab, its cameras, its power, the reset of its parts, the portable PC's lid. Game thread only.
void Install(coop::net::Session& session);

// The family's per-tick Tick calls, each in its perf bucket and walk timer, in the fan-out's order. Game thread only.
void Tick(coop::net::Session& session);

}  // namespace coop::subsystems::devices
