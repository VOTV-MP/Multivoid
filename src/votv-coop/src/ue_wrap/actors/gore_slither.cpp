// ue_wrap/actors/gore_slither.cpp -- see ue_wrap/actors/gore_slither.h.

#include "ue_wrap/actors/gore_slither.h"

#include "ue_wrap/core/field_io.h"

#include <random>

namespace ue_wrap::gore_slither {

bool SeedSquirmPhase(void* slither) {
    static std::mt19937 rng{std::random_device{}()};
    std::uniform_real_distribution<float> phase(0.f, 1.f);
    return ue_wrap::field_io::WriteFloatProperty(slither, L"timeAnim", phase(rng));
}

}  // namespace ue_wrap::gore_slither
