// coop/dev/goose_red.h -- [dev] the red arms of the goose drill (the goose_red row), read by the product code they
// break. Never set in play.

#pragma once

#include <cstdint>

namespace coop::dev::goose_red {

enum class Red : uint8_t {
    Off,
    Serve,  // the host: a Rufus's player is picked and not served to it
    Hit,    // the host: a Rufus's hurt on a guest is not sent
};

// Is `red` the row's value? The row is read once. Any thread.
bool Is(Red red);

}  // namespace coop::dev::goose_red
