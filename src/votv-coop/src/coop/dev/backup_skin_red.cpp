// coop/dev/backup_skin_red.cpp -- see coop/dev/backup_skin_red.h.

#include "coop/dev/backup_skin_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::backup_skin_red {
namespace {

Arm Read() {
    const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::backup_skin_drill_red);
    if (v == "none") return Arm::None;
    if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) {
        UE_LOGW("backup_skin_drill: backup_skin_drill_red=%hs is ignored outside a process the test rig started",
                v.c_str());
        return Arm::None;
    }
    UE_LOGW("backup_skin_drill: red arm %hs is on -- a part of the backup skin is broken on purpose", v.c_str());
    if (v == "nobackup") return Arm::NoBackup;
    if (v == "noconverge") return Arm::NoConverge;
    return Arm::OldWalk;
}

}  // namespace

bool Is(Arm arm) {
    static const Arm on = Read();
    return on == arm;
}

}  // namespace coop::dev::backup_skin_red
