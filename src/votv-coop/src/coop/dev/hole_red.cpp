// coop/dev/hole_red.cpp -- see coop/dev/hole_red.h.

#include "coop/dev/hole_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <string>

namespace coop::dev::hole_red {

bool Is(const char* arm) {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::hole_red);
    return v == arm;
}

}  // namespace coop::dev::hole_red
