// coop/dev/hexpillar_red.h -- [dev] the red arms of the basalt pillars' drill (the hexpillar_red row), read by the product
// code they break: each removes one half, and its arm must say FAIL. Never set in play.

#pragma once

namespace coop::dev::hexpillar_red {

// Is `arm` the row's value? The row is read once. Any thread.
bool Is(const char* arm);

}  // namespace coop::dev::hexpillar_red
