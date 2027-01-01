// coop/dev/slapper_red.cpp -- see coop/dev/slapper_red.h.

#include "coop/dev/slapper_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::slapper_red {
namespace {

const std::string& Arm() {
    static const std::string arm = [] {
        std::string v = coop::config::ResolveEnum(coop::config_registry::rows::slapper_red);
        if (v != "off" && coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
            UE_LOGW("births: slapper_red=%hs is ignored outside a process the test rig started", v.c_str());
            v = "off";
        }
        return v;
    }();
    return arm;
}

}  // namespace

bool GateUnserved() { return Arm() == "gate"; }
bool TargetUnserved() { return Arm() == "target"; }
bool AnyoneMet() { return Arm() == "anyone"; }
bool DeedUnnoted() { return Arm() == "deed"; }
bool LeaverStays() { return Arm() == "leave"; }
bool ThingUnstreamed() { return Arm() == "back"; }

}  // namespace coop::dev::slapper_red
