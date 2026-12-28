// coop/dev/easter_red.h -- [dev] the red arms of the Easter drill (the easter_red row), read by the product code they break.
// Never set in play.

#pragma once

#include <cstdint>

namespace coop::dev::easter_red {

enum class Red : uint8_t {
    Off,
    Tell,    // the host: no step is told
    Join,    // the host: a joiner is told nothing of the bunny's stage
    Ask,     // the client: its talk's end and its egg are cancelled and asked of nobody
    Keep,    // the client: the egg the bunny took stays in the hand
    Rows,    // the client: its zone, egg places and bunnies lay and shoot of their own
    Rocket,  // the client: the host's rocket is not shown
    Hide,    // the client: the host's hidden bunny stays in sight
};

// Is `red` the row's value? The row is read once. Any thread.
bool Is(Red red);

}  // namespace coop::dev::easter_red
