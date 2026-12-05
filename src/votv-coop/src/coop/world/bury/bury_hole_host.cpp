// coop/world/bury/bury_hole_host.cpp -- see coop/world/bury/bury_hole_host.h.

#include "coop/world/bury/bury_hole_host.h"

#include "ue_wrap/core/log.h"

namespace coop::bury_hole_host {
namespace {
uint32_t g_asks = 0;
}  // namespace

void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask) {
    if (g_asks++ == 0)
        UE_LOGI("bury: slot %u's first dig ask (op %u) arrived; the judge is not in this build (counted, said once)", static_cast<unsigned>(slot),
                static_cast<unsigned>(ask.op));
}

}  // namespace coop::bury_hole_host
