// coop/dev/buildmark_red.cpp -- see coop/dev/buildmark_red.h.

#include "coop/dev/buildmark_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::buildmark_red {
namespace {

Arm Read() {
    const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::buildmark_red);
    if (v == "off") return Arm::None;
    if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
        UE_LOGW("buildmark: buildmark_red=%hs is ignored outside a process the test rig started", v.c_str());
        return Arm::None;
    }
    UE_LOGW("buildmark: red arm %hs is on -- a part of the build mark is broken on purpose", v.c_str());
    if (v == "trust") return Arm::Trust;
    if (v == "row") return Arm::Row;
    if (v == "hash") return Arm::Hash;
    if (v == "browser") return Arm::Browser;
    return Arm::Size;
}

}  // namespace

bool Is(Arm arm) {
    static const Arm on = Read();
    return on == arm;
}

}  // namespace coop::dev::buildmark_red
