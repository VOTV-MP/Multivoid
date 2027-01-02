// coop/dev/guest_acts_red.cpp -- see coop/dev/guest_acts_red.h.

#include "coop/dev/guest_acts_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <string>

namespace coop::dev::guest_acts_red {

bool Is(const char* arm) {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::guest_acts_red);
    return v == arm;
}

}  // namespace coop::dev::guest_acts_red
