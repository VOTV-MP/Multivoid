// coop/creatures/kerfus_wheel.h -- the plain kerfur's wheel, an actor of its own that every machine spawns for its own copy
// and that no lane carries. The Kerfus's body is what crosses, so the wheel follows it: a hold of the wheel streams the
// body (coop/player/local_streams), and a wheel left behind by a body its pose moved is set back on its slot here, on
// every machine but the one whose hand has it. Game thread.

#pragma once

#include <cstdint>

namespace coop::kerfus_wheel {

// One Kerfus's tick, on the host and on a client (kerfus_state, kerfus_brain).
// On the tick: the physics step leaves the wheel behind and nothing announces it.
void OnTick(void* kerfus);

enum class Red : uint8_t { Off, Hold, Seat };  // [dev] kerfus_wheel_red
bool Is(Red arm);                              // whether the row names `arm`; it is read once

}  // namespace coop::kerfus_wheel
