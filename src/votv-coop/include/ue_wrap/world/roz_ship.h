// ue_wrap/world/roz_ship.h -- the Rozital ship over the base (roz_anim_C), as its own Blueprint keeps it. Game thread.
#pragma once

namespace ue_wrap::roz_ship {

struct State {
    float windup = 0.f;      // over 0 from its trigger's run until it shows itself
    bool active = false;     // its beam is up
    bool gone = false;       // it attacked and vanished (`disappeared`)
};

// False when a field does not read.
bool Read(void* ship, State& out);

// A player came into its sphere: the ship attacks and vanishes. `player` is a mainPlayer_C. False when the call did not run.
bool CallSphereEntered(void* ship, void* player);

}  // namespace ue_wrap::roz_ship
