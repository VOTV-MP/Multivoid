// coop/dev/dropper_red.cpp -- see coop/dev/dropper_red.h.

#include "coop/dev/dropper_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::dropper_red {
namespace {

Red Read() {
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::dropper_red);
    if (v == "off") return Red::Off;
    UE_LOGW("alien_dropper: red arm %hs is on -- a part of the saucer's lane is broken on purpose", v.c_str());
    return v == "tell" ? Red::Tell : v == "join" ? Red::Join : v == "graph" ? Red::Graph : v == "down" ? Red::Down
         : v == "power" ? Red::Power : v == "cure" ? Red::Cure : v == "rise" ? Red::Rise : Red::Off;
}

}  // namespace

bool Is(Red red) {
    static const Red on = Read();
    return on == red;
}

}  // namespace coop::dev::dropper_red
