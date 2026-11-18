// coop/dev/building_state_drill.cpp -- the building state drill's setting; see coop/dev/building_state_drill.h.

#include "coop/dev/building_state_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <string>

namespace coop::dev::building_state_drill {

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::building_state_drill);
        if (v == "green") return Arm::Green;
        if (v == "birth_off") return Arm::BirthOff;
        if (v == "xform_off") return Arm::XformOff;
        if (v == "record_off") return Arm::RecordOff;
        if (v == "crack_off") return Arm::CrackOff;
        if (v == "inert_off") return Arm::InertOff;
        if (v == "destroy_off") return Arm::DestroyOff;
        if (v == "replay_state_off") return Arm::ReplayStateOff;
        return Arm::Off;
    }();
    return arm;
}

}  // namespace coop::dev::building_state_drill
