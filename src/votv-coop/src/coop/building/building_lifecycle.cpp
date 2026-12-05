// coop/building/building_lifecycle.cpp -- see coop/building/building_lifecycle.h.

#include "coop/building/building_lifecycle.h"

#include "coop/building/building_adopt.h"
#include "coop/building/building_apply.h"
#include "coop/building/building_birth.h"
#include "coop/building/building_inert.h"
#include "coop/building/building_laid_ask.h"
#include "coop/building/building_nail.h"
#include "coop/element/death_seam.h"
#include "coop/element/identity_destroy.h"  // RetireMirror
#include "coop/element/mirror_managers.h"   // BuildingMirrors
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>

namespace coop::building_lifecycle {
namespace {

namespace EL = coop::element;

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_listening = false;   // the world-change listener is registered
bool g_subscribed = false;  // the death seam takes the lane's handler

// A piece's actor ended its play, destroyed or streamed out with its level: its row is released, after the host's piece has
// told the clients (building_birth). A streamed-out piece comes back as a new actor, which the host's next walk
// enrols and a joiner's next replay binds.
void OnPieceEnd(const EL::death_seam::Death& death) {
    coop::building_birth::OnPieceEnd(death);
    coop::building_nail::OnCopyEnd(death.eid);
    EL::RetireMirror(death.eid);
}

// The world changed: the rows named actors of the world left, and the copies still being looked up were looked up in it.
void OnWorldChange() noexcept {
    coop::building_birth::Clear();
    coop::building_apply::Clear();
    coop::building_nail::Clear();
    coop::building_laid_ask::Clear();
    EL::BuildingMirrors().DrainAll();
    coop::building_adopt::Reset();
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::building_birth::Install();
    coop::building_apply::Install();
    coop::building_laid_ask::Install(session);
    if (!g_listening) {
        g_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange, "building_lifecycle");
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

void Tick() {
    coop::building_birth::TickWatches();
    coop::building_apply::Tick();
    coop::building_inert::TickWatches();
    coop::building_nail::TickWatches();
    coop::building_laid_ask::Tick();
}

void OnSessionEnd() {
    coop::building_birth::Clear();
    coop::building_apply::Clear();
    coop::building_nail::Clear();
    coop::building_laid_ask::Clear();
    const size_t rows = EL::BuildingMirrors().DrainAll();
    if (rows > 0) UE_LOGI("building_lifecycle: session end -- %zu piece row(s) dropped, the actors left as they are", rows);
}

}  // namespace coop::building_lifecycle
