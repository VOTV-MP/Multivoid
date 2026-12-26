// coop/dev/skins_screen_red.cpp -- see coop/dev/skins_screen_red.h.

#include "coop/dev/skins_screen_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <string>

namespace coop::dev::skins_screen_red {
namespace {

std::atomic<bool> g_refuseNext{false};

Arm Read() {
    const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::skins_screen_drill);
    if (v != "no_news" && v != "no_front" && v != "eager_mark" && v != "entry_last") return Arm::None;
    if (coop::config::ReadEnv("VOTVCOOP_CAN_EPOCH").empty()) return Arm::None;
    UE_LOGW("skins_screen_drill: red arm %hs is on -- a part of the Skins screen is broken on purpose", v.c_str());
    if (v == "no_news") return Arm::NoNews;
    if (v == "no_front") return Arm::NoFront;
    return v == "eager_mark" ? Arm::EagerMark : Arm::EntryLast;
}

}  // namespace

bool Is(Arm arm) {
    static const Arm on = Read();
    return on == arm;
}

void RefuseNextWear() { g_refuseNext.store(true, std::memory_order_relaxed); }

bool TakeRefusedWear() { return g_refuseNext.exchange(false, std::memory_order_relaxed); }

}  // namespace coop::dev::skins_screen_red
