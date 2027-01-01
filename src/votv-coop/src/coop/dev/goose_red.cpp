// coop/dev/goose_red.cpp -- see coop/dev/goose_red.h.

#include "coop/dev/goose_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::dev::goose_red {
namespace {

Red Read() {
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::goose_red);
    if (v == "off") return Red::Off;
    UE_LOGW("goose: red arm %hs is on -- a part of the Rufus's lane is broken on purpose", v.c_str());
    return v == "serve" ? Red::Serve : Red::Hit;
}

}  // namespace

bool Is(Red red) {
    static const Red on = Read();
    return on == red;
}

}  // namespace coop::dev::goose_red
