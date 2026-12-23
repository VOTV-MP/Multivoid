// coop/dev/hurt_tint_drill_detail.h -- private to the hurt tint drill: the judgements of one reading of the body's slots
// against another (hurt_tint_drill_checks.cpp), which its steps (hurt_tint_drill.cpp) end the run by. Game thread.
#pragma once

#include "ue_wrap/engine/engine_hurt_flash.h"

#include <vector>

namespace coop::dev::hurt_tint_drill::detail {

using Slots = std::vector<ue_wrap::engine::HurtSlot>;

inline constexpr const char* kTag = "hurt-tint";

enum class Check { Ok, Fail, Invalid };
struct Finding {
    Check check = Check::Ok;
    char why[256] = {};
};

const char* MeshName(const ue_wrap::engine::HurtSlot& slot);

// Every slot of `base` that had a picture shows a render target in its place, on an instance of what the slot wore.
Finding CheckTinted(const Slots& base, const Slots& now);
// Every slot holds `base`'s material, own override and picture.
Finding CheckRestored(const Slots& base, const Slots& now);
// Every render target of `red` is the same object in `now`.
Finding CheckSameTargets(const Slots& red, const Slots& now);
// Each tinted target's pixels against its original drawn plain: green and blue's share down, the pattern still there.
Finding CheckRed(const Slots& base, const Slots& now);
// The same pair by their see-through pixels: a cut-out part must not turn solid. INVALID on a skin without one.
Finding CheckHoles(const Slots& base, const Slots& now);

}  // namespace coop::dev::hurt_tint_drill::detail
