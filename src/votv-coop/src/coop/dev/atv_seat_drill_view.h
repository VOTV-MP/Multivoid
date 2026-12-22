// coop/dev/atv_seat_drill_view.h -- private to the ATV seat drill: the recorder of the rider's view. While armed it takes one sample
// per frame on the peer that runs it (the frame's length, the eye, the ATV's root and the player's place), and after Stop it reduces
// them to the rest and run windows: how far the eye steps in the ATV's axes, how far the player stands from its seat, and how smooth
// the ATV's own motion is on this copy. Every call is for the drill's thread; the samples are taken on the game thread. Dev only.
#pragma once

#include <string>

namespace coop::dev::atv_seat_drill::view {

inline constexpr float kRestWindowS = 2.f;   // the rest window: the first seconds of frame time recorded, seated on the braked ATV
inline constexpr float kRunShare = 0.7f;     // a run frame's root speed is over this share of the top speed
inline constexpr int kMinRunFrames = 30;     // under this many run frames a judged view is INVALID; few frames push the p99 to the worst one

// One measure over a window, cm or cm/s.
struct Spread {
    float p50 = 0.f, p95 = 0.f, p99 = 0.f, max = 0.f;
};
struct Window {
    int frames = 0;
    float speed = 0.f;        // the mean root speed, cm/s
    Spread eyeStep;           // the eye in the ATV's axes, this frame against the last
    float seatOffMax = 0.f;   // the player's place against its seat's
    Spread carJerk;           // the root's velocity, this frame against the last
};
struct Report {
    Window rest, run;
    float seatOffMax = 0.f;   // over every recorded frame
    bool full = false;        // the sample store ran out before Stop
};

// Arms the recorder for the ATV under `key`. `seat` 1..3 is the passenger seat this peer rides, 0 for the driver. `lag` is the red
// `view_lag`: the rider is detached and moved to its seat by hand, one frame late. False when the frame tick was not taken.
bool Start(const std::wstring& key, int seat, bool lag);
void Stop();               // no sample is taken once it returns
float Seconds();           // the frame time recorded so far
float WorstSeatOffCm();    // the largest distance from the seat so far; 0 for a driver
Report Reduce(float topCmPerS);                             // after Stop
void Say(const char* role, int seat, const Report& report);   // one `atv-seat VIEW` line per window

}  // namespace coop::dev::atv_seat_drill::view
