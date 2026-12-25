// coop/props/part_wake.cpp -- see coop/props/part_wake.h.

#include "coop/props/part_wake.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/props/active_drive.h"  // NowMs
#include "coop/props/named_child.h"   // ForEachNamed: the five parts

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/engine/engine_attach.h"  // ReadActorRootBodyAwake

#include <cstdint>

namespace coop::part_wake {
namespace {

constexpr uint64_t kReadMs = 250;
uint64_t g_nextReadMs = 0;
void (*g_awake)(void* part) = nullptr;   // the call under way, for ForEachNamed's plain function

void Read(void* part) {
    if (ue_wrap::engine::ReadActorRootBodyAwake(part) == 1) g_awake(part);
}

}  // namespace

void Tick(coop::net::Session& s, void (*awake)(void* part)) {
    UE_ASSERT_GAME_THREAD("part_wake::Tick");
    if (!s.connected()) return;   // a host alone reads nothing
    const uint64_t now = coop::active_drive::NowMs();
    if (now < g_nextReadMs) return;
    g_nextReadMs = now + kReadMs;
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::part_wake_off);   // the red arm
    if (s_off) return;
    g_awake = awake;
    coop::named_child::ForEachNamed(&Read);
}

}  // namespace coop::part_wake
