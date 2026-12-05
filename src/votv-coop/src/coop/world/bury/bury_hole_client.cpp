// coop/world/bury/bury_hole_client.cpp -- see coop/world/bury/bury_hole_client.h.

#include "coop/world/bury/bury_hole_client.h"

#include "ue_wrap/core/log.h"

namespace coop::bury_hole_client {
namespace {
uint32_t g_ops = 0, g_answers = 0;
}  // namespace

void OnMessage(const coop::bury_wire::Message& msg) {
    if (g_ops++ == 0)
        UE_LOGI("bury: the host's first hole op (%u) arrived; the copies are not in this build (counted, said once)", static_cast<unsigned>(msg.op));
}

void OnAnswer(const coop::bury_wire::Answer& answer) {
    if (g_answers++ == 0)
        UE_LOGI("bury: the host's first answer (reason %u) arrived; its text is not in this build (counted, said once)",
                static_cast<unsigned>(answer.reason));
}

}  // namespace coop::bury_hole_client
