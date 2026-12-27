// coop/dev/catalog_red.cpp -- see coop/dev/catalog_red.h.

#include "coop/dev/catalog_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <string>

namespace coop::dev::catalog_red {
namespace {

std::atomic<bool> g_stale{false};

Arm Read() {
    const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::catalog_drill);
    if (v != "split_set" && v != "no_adult" && v != "lost_job") return Arm::None;
    if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return Arm::None;
    UE_LOGW("catalog_drill: red arm %hs is on -- a part of the model catalog is broken on purpose", v.c_str());
    if (v == "split_set") return Arm::SplitSet;
    return v == "no_adult" ? Arm::NoAdult : Arm::LostJob;
}

}  // namespace

bool Is(Arm arm) {
    static const Arm on = Read();
    return on == arm;
}

void ForceStale() { g_stale.store(true); }

bool TakeStale() { return g_stale.exchange(false); }

}  // namespace coop::dev::catalog_red
