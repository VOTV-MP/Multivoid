// coop/world/bury/bury_use_client.cpp -- see coop/world/bury/bury_use_client.h.

#include "coop/world/bury/bury_use_client.h"

#include "ue_wrap/core/log.h"

namespace coop::bury_use_client {
namespace {

uint32_t g_consumed = 0;

}  // namespace

void OnConsumed(uint32_t) { ++g_consumed; }

void OnDisconnect() {
    if (g_consumed != 0) UE_LOGI("bury: this session the host answered %u use(s) as consumed", g_consumed);
    g_consumed = 0;
}

}  // namespace coop::bury_use_client
