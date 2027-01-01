// coop/dev/furfur_red.h -- [dev] the red arms of the Furfur drill (the furfur_red row), read by the product code they
// break: each removes one half, on the machine that has that half, and its run must say FAIL at its own leg
// (coop/dev/furfur_drill.h). Never set in play.

#pragma once

#include <cstdint>

namespace coop::dev::furfur_red {

enum class Red : uint8_t {
    Off,
    GazeOff,      // the host: the sight test reads the host's own rendered answer
    DreamAll,     // the host: a guest's Furfur reads as seen at its disappear, so the host bears its dreamer
    DreamRowOff,  // the host: its Furfur's dreamer is sent to the guests
    HauntOff,     // every peer: each Furfur haunts the host
    StateOne,     // the host: a state goes to the haunted player alone
    LookOff,      // every peer: a Furfur's eyes look at each machine's own player
    ToiletOwn,    // every peer: a guest's toilet bears its own Furfur
    ToiletHourOff,  // the host: a toilet ask is taken at any hour
    BurnerOff,    // the host: a wend skull's Furfurs haunt the player nearest it
    LetGoOff,     // the host: a showing whose player is gone is not sent to its end
};

// Whether `red` is the arm set. The row is read once. Any thread.
bool Is(Red red);

}  // namespace coop::dev::furfur_red
