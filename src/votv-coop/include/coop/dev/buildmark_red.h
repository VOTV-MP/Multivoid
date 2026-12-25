// coop/dev/buildmark_red.h -- [dev] the red arms of the build mark's proof (the buildmark_red row), as the product code
// reads them, each at one place. Read once per process; with the row off an ask costs one test. An arm is honoured only
// in a process the test rig started, which carries the run's epoch, so a player's ini line alone breaks nothing.

#pragma once

#include <cstdint>

namespace coop::dev::buildmark_red {

enum class Arm : uint8_t {
    None,
    Trust,    // the host takes any held signature as good
    Row,      // the host leaves the mark's byte of a roster row at 0
    Hash,     // the host marks by an equal hash instead of a signature
    Browser,  // a lobby row's claim is not checked
    Size,     // the host takes a BuildSignature of any size
};

// True when `arm` is the one the row names. Any thread.
bool Is(Arm arm);

}  // namespace coop::dev::buildmark_red
