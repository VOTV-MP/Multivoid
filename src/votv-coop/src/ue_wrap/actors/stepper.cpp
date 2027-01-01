// ue_wrap/actors/stepper.cpp -- see ue_wrap/actors/stepper.h.

#include "ue_wrap/actors/stepper.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::stepper {

namespace R = reflection;

bool PathStart(void* stepper, FVector& out) {
    if (!stepper || !R::IsLive(stepper)) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(stepper), L"walkPath");
    if (off < 0) return false;
    field_io::TArrayView path{};
    std::memcpy(&path, static_cast<const uint8_t*>(stepper) + off, sizeof(path));
    if (!path.data || path.num <= 0) return false;
    std::memcpy(&out, path.data, sizeof(out));
    return true;
}

}  // namespace ue_wrap::stepper
