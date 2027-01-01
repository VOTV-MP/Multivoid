// coop/dev/drill_reds.cpp -- see coop/dev/drill_reds.h.

#include "coop/dev/drill_reds.h"

#include "ue_wrap/core/log.h"

namespace coop::dev {

std::string DrillReds::List(uint32_t bits) const {
    std::string names;
    for (size_t i = 0; i < count_; ++i)
        if (bits & (1u << i)) names += (names.empty() ? "" : ", ") + std::string(names_[i]);
    return names;
}

DrillReds::Result DrillReds::Check(const char* step, uint32_t explains, bool ok, const char* text) {
    UE_LOGI("[%s] %s, %s: %s", tag_, step, ok ? "as it must be" : "not as it must be", text);
    if (ok) return Result::Held;
    const uint32_t shown = explains & armed;
    if (!shown) return Result::Fail;
    seen |= shown;
    UE_LOGW("[%s] FAIL under the red %s, %s: %s", tag_, List(shown).c_str(), step, text);
    return seen == armed ? Result::AllSeen : Result::Shown;
}

}  // namespace coop::dev
