// coop/dev/easter_red.cpp -- see coop/dev/easter_red.h.

#include "coop/dev/easter_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::easter_red {
namespace {

Red Read() {
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::easter_red);
    if (v == "off") return Red::Off;
    UE_LOGW("easter_sync: red arm %hs is on -- a part of the Easter lane is broken on purpose", v.c_str());
    return v == "tell" ? Red::Tell : v == "join" ? Red::Join : v == "ask" ? Red::Ask : v == "keep" ? Red::Keep
         : v == "rows" ? Red::Rows : v == "rocket" ? Red::Rocket : v == "hide" ? Red::Hide : Red::Off;
}

}  // namespace

bool Is(Red red) {
    static const Red on = Read();
    return on == red;
}

}  // namespace coop::dev::easter_red
