// coop/dev/laptop_power_walk.h -- [dev] a walk of this peer's player to the base computer, within a player's reach of
// it, for the drills that have a client press the computer's power button (the host's reach check refuses a press
// from farther away). The director walks it (coop/dev/director): a stand on a ring about the computer that a NavMesh
// route reaches, and the next stand when one is not reached. Polled from a drill's game-thread tick.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace coop::director { struct BackgroundWalk; }

namespace coop::dev::laptop_power_walk {

class Walk {
public:
    enum class State { Working, Reached, Failed };
    // Starts the walk at its first call. Game thread.
    State Poll();
    // Why it failed; static text.
    const char* Why() const { return why_; }
    // Ends a walk in flight and forgets it.
    void Reset();

private:
    State Fail(const char* why);
    bool Start(std::size_t stand);

    std::shared_ptr<coop::director::BackgroundWalk> walk_;
    std::vector<ue_wrap::FVector> stands_;
    ue_wrap::FVector at_{};
    std::size_t stand_ = 0;
    const char* why_ = "";
    State state_ = State::Working;
};

}  // namespace coop::dev::laptop_power_walk
