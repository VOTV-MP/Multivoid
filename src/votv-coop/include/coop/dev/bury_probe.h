// coop/dev/bury_probe.h -- [dev] the bury lane's measure probe (the bury_probe row): what the underground garbage spawner is
// set to, how the dirt mounds come and go, whether a puppet answers the mound's own overlap, and what a susDirtHole holds.
// Reads only, nothing on the wire; the host ends it with `rig: VERDICT bury-probe DONE` or `... INVALID -- <what is missing>`.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::bury_probe {

// Per frame, game thread. A latched read when the probe is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::bury_probe
