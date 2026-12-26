// coop/dev/murderfur_red.h -- [dev] the red arms of the murder kerfur's drill (the murderfur_red row), read by the
// product code they break: each removes one half, on the machine that has that half, and its arm must say FAIL.
// Never set in play.

#pragma once

#include <cstdint>

namespace coop::dev::murderfur_red {

enum class Red : uint8_t {
    Off,
    Brain,  // the client: the copy's graph runs whole, so it hunts and hurts on its own
    Event,  // the host: no event count is kept for a murder kerfur
    Bind,   // the client: a bound copy gets no presentation, no event count and no looks
    Look,   // the host: no look of a murder kerfur is sent
    Aim,    // the host: the spike's aim is not sent
    Claim,  // the host: a guest's blow at the kerfur is judged as one at a plain prop
    Hit,    // the host: the kerfur's hit on a guest is not sent
    Serve,     // the host: the kerfur's target is chosen and said, and nothing is served to it
    Retarget,  // the host: its attack on a player's body does not make that player its target
    Grave,     // the host: the fixture lane sends no grave
    Step,      // the client: a later step is not applied to the grave's copy
    Timer,     // the client: the copy's own dig timer is not cancelled
    Kind,      // the host: a grave's number is not checked to name a grave
    Birth,     // the client: the copy's two births are not cancelled
    Join,      // the client: a copy's first step is applied as a later one
    Census,    // the client: the census-end leaves a grave nothing named
    Alone,     // the host with no guest: the client's refusals run on it
    Ask,       // the host: every grave ask is refused as no grave
    Finish,    // the host: a grave dug through is not refused
};

// Is `red` the row's value? The row is read once. Any thread.
bool Is(Red red);

}  // namespace coop::dev::murderfur_red
