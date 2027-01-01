// coop/building/wall_act.h -- [dev] what the host said to its guests' wall acts (coop/building/wall_act.cpp), for the build
// place drill. Read only from src/coop/dev/; counted always. Game thread.
#pragma once

#include <cstdint>

namespace coop::wall_act::dev {

struct Counts {
    uint32_t ran = 0;       // HOST: guests' acts run on the host's wall
    uint32_t refused = 0;   // HOST: guests' acts refused
};
Counts Read();

}  // namespace coop::wall_act::dev
