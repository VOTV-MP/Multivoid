// ue_wrap/core/safe_read.h -- a read of memory that may not be mapped, answered with false instead of a fault.
//
// For an address that is a guess (a slot of an engine object whose layout no dump gives, a pointer found by inspection):
// the copy runs under SEH, so a wrong address costs one refused read. Engine-wrapper layer (principle 7).

#pragma once

#include <cstddef>

namespace ue_wrap {

// Copies `n` bytes from `from` to `to`; false, with `to` unspecified, when any byte of the source cannot be read.
bool SafeReadBytes(const void* from, void* to, size_t n);

}  // namespace ue_wrap
