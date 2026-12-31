// coop/world/argy_spawner.cpp -- see coop/world/argy_spawner.h.

#include "coop/world/argy_spawner.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // argy_spawner_off: the argy drill's host red
#include "coop/creatures/served_player.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <atomic>

namespace coop::argy_spawner {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;

std::atomic<N::Session*> g_session{nullptr};

}  // namespace

void Install(N::Session* session) { g_session.store(session, std::memory_order_release); }

const ue_wrap::FVector& MiddleShrimp() {
    // NewBlueprint11_C's tick @26: SphereOverlapActors at (-1100, 2300, 5753), radius 50, for prop_food_shrimp_C; its
    // GetPlayerCharacter(0) is then measured from that shrimp (@33-@37, within 1000).
    static const ue_wrap::FVector kAt{-1100.f, 2300.f, 5753.f};
    return kAt;
}

// A nearest record names no slot, so it outlives the joiner that made it while another guest stays. It goes with the
// spawner, or when the last guest leaves or the session ends (served_player's OnDisconnect), and is made again at the
// next world-ready.
void OnPeerWorldReady(uint8_t slot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Host) return;
    // [dev] argy_spawner_off, the argy drill's host red: the spawner keeps reading the host's own player.
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::argy_spawner_off);
    if (off) {
        UE_LOGI("argy_spawner: off (argy_spawner_off) -- the spawner reads the host");
        return;
    }
    for (void* sp : R::FindObjectsByClass(L"NewBlueprint11_C")) {
        if (!sp || !R::IsLive(sp) || R::NameStartsWith(R::NameOf(sp), L"Default__")) continue;
        if (SP::ServedSlot(sp) == SP::kNearestSlot) continue;
        if (!SP::ServeNearest(sp, MiddleShrimp(), SP::kPlayerCharacter)) {
            UE_LOGW("argy_spawner: the spawner could not be served (its seam is not ready); it reads the host");
            continue;
        }
        UE_LOGI("argy_spawner: the spawner reads the player nearest its middle shrimp (slot %u's world ready)",
                static_cast<unsigned>(slot));
    }
}

}  // namespace coop::argy_spawner
