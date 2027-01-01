// coop/dev/hexpillar_red.cpp -- see coop/dev/hexpillar_red.h.

#include "coop/dev/hexpillar_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <string>

namespace coop::dev::hexpillar_red {

bool Is(const char* arm) {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::hexpillar_red);
    return v == arm;
}

}  // namespace coop::dev::hexpillar_red
