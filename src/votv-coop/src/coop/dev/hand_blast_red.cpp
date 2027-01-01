// coop/dev/hand_blast_red.cpp -- see coop/dev/hand_blast_red.h.

#include "coop/dev/hand_blast_red.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <string>

namespace coop::dev::hand_blast_red {

bool Is(Red r) {
    static const Red s_red = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::hand_blast_red);
        return v == "ask" ? Red::Ask : v == "judge" ? Red::Judge : v == "copy" ? Red::Copy : Red::Off;
    }();
    return s_red == r;
}

}  // namespace coop::dev::hand_blast_red
