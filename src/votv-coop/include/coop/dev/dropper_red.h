// coop/dev/dropper_red.h -- [dev] the red arms of the horde saucer's drill (the dropper_red row), read by the product code
// they break. Never set in play.

#pragma once

#include <cstdint>

namespace coop::dev::dropper_red {

enum class Red : uint8_t {
    Off,
    Tell,   // the host: no step is told
    Join,   // the host: a joiner is told nothing of a saucer that stands
    Graph,  // the client: the copy's own graph runs
    Down,   // the client: the copy does not descend
    Power,  // the client: the power reaches nobody
    Cure,   // the client: the bleeding stays
    Rise,   // the client: the copy does not leave
};

// Is `red` the row's value? The row is read once. Any thread.
bool Is(Red red);

}  // namespace coop::dev::dropper_red
