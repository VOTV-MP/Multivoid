// coop/dev/tick_probe_plate.h -- the tick probe's measure of the name plates (tick_probe_turn). Before each world tick
// every shown plate's last written place is set beside the head projected again: the last frame has been drawn and
// nothing has moved since. Then the view is turned, so the next frame's plates have something to follow. Called by
// coop/dev/tick_probe.

#pragma once

#include <cstdint>

namespace coop::dev::tick_probe_plate {

// The pixels between a plate and its head, over the frames in which the head's projection moved.
struct Errors {
    uint32_t n = 0, under2 = 0;
    double   sumPx = 0.0;
    float    maxPx = 0.f;
    void   Add(float px);
    void   Add(const Errors& other);
    double MeanPx() const { return n ? sumPx / n : 0.0; }
    double Under2Percent() const { return n ? under2 * 100.0 / n : 0.0; }
};

// Before a world tick of the gameplay world, on the game thread: measures the shown plates, then turns the local view
// by `degreesPerSecond` of real time. Empty, and nothing turned, without a local player and controller.
Errors BeforeTick(int degreesPerSecond);

}  // namespace coop::dev::tick_probe_plate
