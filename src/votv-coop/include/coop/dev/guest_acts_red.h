// coop/dev/guest_acts_red.h -- [dev] the red arms of the guest's acts drill (the guest_acts_red row), read by the product
// code they break: each removes one half, and the drill must say FAIL. Never set in play.

#pragma once

namespace coop::dev::guest_acts_red {

// Is `arm` the row's value? The row is read once. Any thread.
bool Is(const char* arm);

}  // namespace coop::dev::guest_acts_red
