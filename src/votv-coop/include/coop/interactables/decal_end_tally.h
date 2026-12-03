// coop/interactables/decal_end_tally.h -- DEV-DRILL ONLY: the ends of a decal each lane sent or applied, by class and place.
//
// A cleaned decal may be ended by the grime lane (a place key) and by the spill lane (class and spot), on the same client. The
// drills that measure it read how many ends of THIS decal each lane sent (the host) or applied (a client), so an end of another
// decal (a leaf the wind rakes, a mark that dries) is never counted. Each lane notes an end where it sends or applies it; the
// list is bounded and the oldest is dropped. Any thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::decal_end_tally {

enum class Lane : uint8_t { GrimeSent, GrimeApplied, SpillSent, SpillApplied };

// An end of a decal of `cls` (empty when the lane could not read it) at `at`.
void Note(Lane lane, const std::wstring& cls, const ue_wrap::FVector& at);

// A place the grime lane keeps as the float's own bits (its exact key).
ue_wrap::FVector AtBits(uint32_t x, uint32_t y, uint32_t z);

// The ends `lane` noted since the last Clear whose place lies within `tolCm` of `at` and whose class is `cls` (an end with no
// class matches any).
uint32_t CountAt(Lane lane, const std::wstring& cls, const ue_wrap::FVector& at, float tolCm);

// Forgets every end noted.
void Clear();

}  // namespace coop::decal_end_tally
