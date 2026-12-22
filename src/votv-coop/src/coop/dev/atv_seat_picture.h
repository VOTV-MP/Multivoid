// coop/dev/atv_seat_picture.h -- private to the ATV drills (the riders' and the seats'): a picture of who sits on an ATV, for a
// person to look at and never a part of a verdict. The peer that takes it turns its camera at a point and logs `rig: SHOT <label>`
// for the rig's watcher. Dev only; called from a drill's own thread.
#pragma once

#include "ue_wrap/core/types.h"

#include <string>

namespace coop::dev::atv_seat_picture {

struct Shot {
    std::wstring key;               // the ATV
    std::string label;
    bool stage = false;             // this peer is first put on foot beside the ATV, once per life, by the game's own teleport
    void* (*other)() = nullptr;     // a body beside the ATV the stand keeps clear of (the riders drill's kerfur), or none. Game thread
    bool (*aborted)() = nullptr;    // the drill has ended
};

// The picture with this peer's camera at `aim` (in the world). A peer that cannot take it logs the reason, each reason once: a
// seated player has no controller to turn.
void Take(const Shot& shot, const ue_wrap::FVector& aim);

// The host sets the game's clock to noon, which time_sync carries to every peer. A clock that does not resolve in 5 s is logged.
void SetNoon(bool (*aborted)());

}  // namespace coop::dev::atv_seat_picture
