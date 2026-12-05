// coop/world/bury/bury_client.cpp -- see coop/world/bury/bury_client.h.

#include "coop/world/bury/bury_client.h"

#include "ue_wrap/core/log.h"

namespace coop::bury_client {
namespace {

namespace N = coop::net;

uint32_t g_heard[N::bury_op::kMoundDrainDone + 1] = {};

}  // namespace

void OnMessage(const coop::bury_wire::Message& msg) {
    if (msg.op >= sizeof(g_heard) / sizeof(g_heard[0])) return;
    if (g_heard[msg.op]++ == 0) UE_LOGI("bury: first mound message of op %u heard (id %u)", static_cast<unsigned>(msg.op), msg.id);
}

}  // namespace coop::bury_client
