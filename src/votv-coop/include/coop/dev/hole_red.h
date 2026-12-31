// coop/dev/hole_red.h -- [dev] the red arms of the Hole Repair's drill (the hole_red row), read by the product code they
// break: each removes one half, and its arm must say FAIL. Never set in play.

#pragma once

namespace coop::dev::hole_red {

// Is `arm` the row's value? The row is read once. Any thread.
bool Is(const char* arm);

}  // namespace coop::dev::hole_red
