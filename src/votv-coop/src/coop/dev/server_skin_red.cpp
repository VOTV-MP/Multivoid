// coop/dev/server_skin_red.cpp -- see coop/dev/server_skin_red.h.

#include "coop/dev/server_skin_red.h"

#include <atomic>

namespace coop::dev::server_skin_red {
namespace {

std::atomic<uint32_t> g_arms{0};  // a bit per arm

uint32_t Bit(Arm arm) { return 1u << static_cast<uint32_t>(arm); }

}  // namespace

void Set(Arm arm, bool on) {
    if (on) g_arms.fetch_or(Bit(arm));
    else g_arms.fetch_and(~Bit(arm));
}

bool Is(Arm arm) { return (g_arms.load(std::memory_order_relaxed) & Bit(arm)) != 0; }

}  // namespace coop::dev::server_skin_red
