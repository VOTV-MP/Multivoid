// coop/dev/signal_module_drill.h -- [dev] the signal module on a coordinate tower (ini signal_module_drill / env
// VOTVCOOP_SIGNAL_MODULE_DRILL). `on`, a host alone: a module spawned over a tower's platform is stuck to it by the game's own
// component, and what the radio's field reads and what a player beside that tower loses are judged with it hung, with the tower
// broken and mended, with the module far below the platform and with it taken off. `pair` and `join`, both peers: the host hangs it
// after the client is in the world or before, and the client judges its own reading of it and of the tower breaking. One line a
// step and one verdict; the reds are the row's. Not covered: a player's own hands, the look of the lamp. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::signal_module_drill {

// Once per frame tail; one latched read when off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::signal_module_drill
