// coop/dev/frame_gaps.h -- the time between consecutive PRESENTED frames, one number per frame, for a drill that judges a frame cost
// (the ragdoll drill's cost arm). perf_probe counts frames and reports a per-second mean; a mean cannot give a 95th percentile, and a
// pump tick is a timer's, not the frame's, so the frame's own clock is the present.
//
// The recorder is OFF until a drill starts it: disarmed, a frame costs one relaxed bool load. A gap is recorded on the render thread
// (the overlay's Present detour) into a ring; the game thread reads a window of them by serial.

#pragma once

#include <cstdint>
#include <vector>

namespace coop::dev::frame_gaps {

// Start recording from the next frame (the first gap is the one after it). Game thread.
void Start();

// Stop recording. The gaps already recorded stay readable. Game thread.
void Stop();

// How many gaps have been recorded since the process began: a count that only grows. A window is two readings of it. Any thread.
uint64_t Serial();

// The gaps with serial in [from, to), in milliseconds, appended to `out`. False, `out` untouched, when `to` is past Serial() or the
// window is older than the ring holds (a window must be read before the ring wraps over it: about 32000 frames). Game thread.
bool Read(uint64_t from, uint64_t to, std::vector<float>& out);

// One presented frame. Called from the overlay's Present detour, before its gates. Render thread.
void NoteFrame();

}  // namespace coop::dev::frame_gaps
