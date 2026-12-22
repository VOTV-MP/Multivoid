// coop/dev/atv_seat_arm.h -- the ATV seat drill's arms (the `atv_seat_drill` row), for the modules a red turns off. Each red is
// read once, at the one site it disables, as `static const bool off = coop::dev::atv_seat_arm::Is("<value>")`. Dev only: the
// row is off in every shipped run, so every red is false.

#pragma once

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <string>

namespace coop::dev::atv_seat_arm {

// The row's value, resolved on the call.
inline std::string Value() { return coop::config::ResolveEnum(::coop::config_registry::rows::atv_seat_drill); }

// The row names `value` (a red, or a run that passes: `green`, `trio`, `capsule_kept`, `death_leave_off`).
inline bool Is(const char* value) { return Value() == value; }

}  // namespace coop::dev::atv_seat_arm
