// coop/dev/skin_import_red.cpp -- see coop/dev/skin_import_red.h.

#include "coop/dev/skin_import_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::skin_import_red {
namespace {

Arm Read() {
    const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::skin_import_drill);
    if (v == "off" || v == "on" || coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return Arm::None;
    UE_LOGW("skin_import_drill: red arm %hs is on -- a part of skin import is broken on purpose", v.c_str());
    if (v == "no_held") return Arm::NoHeld;
    if (v == "keep_old") return Arm::KeepOld;
    if (v == "blind_delete") return Arm::BlindDelete;
    if (v == "no_order") return Arm::NoOrder;
    return Arm::NoNews;
}

}  // namespace

bool Is(Arm arm) {
    static const Arm on = Read();
    return on == arm;
}

}  // namespace coop::dev::skin_import_red
