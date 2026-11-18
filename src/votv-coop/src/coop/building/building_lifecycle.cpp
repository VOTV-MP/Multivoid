// coop/building/building_lifecycle.cpp -- see coop/building/building_lifecycle.h.

#include "coop/building/building_lifecycle.h"

#include "coop/building/building_adopt.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/death_seam.h"
#include "coop/element/identity_destroy.h"  // RetireMirror
#include "coop/element/mirror_managers.h"   // BuildingMirrors
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>
#include <string>

namespace coop::building_lifecycle {
namespace {

namespace EL = coop::element;

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_listening = false;   // the world-change listener is registered
bool g_subscribed = false;  // the death seam takes the lane's handler

// A piece's actor ended its play, destroyed or streamed out with its level: its row is released. A streamed-out piece
// comes back as a new actor, which the host's next walk enrols and a joiner's next replay binds.
void OnPieceEnd(const EL::death_seam::Death& death) { EL::RetireMirror(death.eid); }

// The world changed: the rows named actors of the world left, and the copies still being looked up were looked up in it.
void OnWorldChange() noexcept {
    EL::BuildingMirrors().DrainAll();
    coop::building_adopt::Reset();
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!g_listening) {
        g_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
        if (!g_listening) UE_LOGE("building_lifecycle: the world-change list is full -- rows end only with their session");
    }
    if (!g_subscribed) {
        EL::death_seam::Install();
        g_subscribed = EL::death_seam::Subscribe(EL::ElementType::Building, &OnPieceEnd);
        if (!g_subscribed) UE_LOGW("building_lifecycle: the death seam took no subscription -- a piece's row is released with its session");
    }
}

coop::net::Session* ActiveSession(coop::net::Role role) {
    auto* s = g_session.load(std::memory_order_acquire);
    return (s && s->connected() && s->role() == role) ? s : nullptr;
}

Arm DrillArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::building_join_drill);
        if (v == "green") return Arm::Green;
        if (v == "enrol_off") return Arm::EnrolOff;
        if (v == "adopt_off") return Arm::AdoptOff;
        if (v == "gone_off") return Arm::GoneOff;
        return Arm::Off;
    }();
    return arm;
}

void OnSessionEnd() {
    const size_t rows = EL::BuildingMirrors().DrainAll();
    if (rows > 0) UE_LOGI("building_lifecycle: session end -- %zu piece row(s) dropped, the actors left as they are", rows);
}

}  // namespace coop::building_lifecycle
