// coop/dev/data_place_red.cpp -- see coop/dev/data_place_red.h.

#include "coop/dev/data_place_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::data_place_red {
namespace {

Arm Read() {
    const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::data_place_drill);
    if (v != "no_refusal" && v != "stale_value") return Arm::None;
    if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return Arm::None;
    UE_LOGW("data_place_drill: red arm %hs is on -- a part of the chosen folder is broken on purpose", v.c_str());
    return v == "no_refusal" ? Arm::NoRefusal : Arm::StaleValue;
}

}  // namespace

bool Is(Arm arm) {
    static const Arm on = Read();
    return on == arm;
}

}  // namespace coop::dev::data_place_red
