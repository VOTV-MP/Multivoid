// coop/dev/skins_convert_red.cpp -- see coop/dev/skins_convert_red.h.

#include "coop/dev/skins_convert_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::skins_convert_red {
namespace {

Arm Read() {
    const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::skins_convert_drill);
    const Arm arm = v == "t_listed"         ? Arm::TListed
                    : v == "lost_rows"      ? Arm::LostRows
                    : v == "stale_apply"    ? Arm::StaleApply
                    : v == "silent_refusal" ? Arm::SilentRefusal
                                            : Arm::None;
    if (arm == Arm::None || coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return Arm::None;
    UE_LOGW("skins_convert_drill: red arm %hs is on -- a part of the tab is broken on purpose", v.c_str());
    return arm;
}

}  // namespace

bool Is(Arm arm) {
    static const Arm on = Read();
    return on == arm;
}

}  // namespace coop::dev::skins_convert_red
