// coop/dev/frame_uncap.h -- what can hold a frame at a fixed rate, read, lifted for a measure and given back: for a drill or a probe
// that judges a frame's cost, which a capped frame hides. One measure at a time. GAME THREAD only.

#pragma once

#include <cstddef>

namespace coop::dev::frame_uncap {

// Reads the holders (logging each) and lifts them. False when nothing could be changed (a value unread) or a console call was
// refused.
bool Uncap();

// Gives back every holder that was changed. Idempotent; true when all were given back.
bool GiveBack();

// Reads the holders again, logging them as at the end of `when`; every one that is back is named in `back` (a space-separated
// list, empty when none is) and lifted again. True when any was back.
bool Relift(const char* when, char* back, size_t size);

}  // namespace coop::dev::frame_uncap
