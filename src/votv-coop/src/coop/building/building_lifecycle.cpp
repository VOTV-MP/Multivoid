// coop/building/building_lifecycle.cpp -- see coop/building/building_lifecycle.h.

#include "coop/building/building_lifecycle.h"

#include "coop/building/build_place.h"
#include "coop/building/building_adopt.h"
#include "coop/building/building_apply.h"
#include "coop/building/building_birth.h"
#include "coop/building/building_inert.h"
#include "coop/building/building_nail.h"
#include "coop/building/building_session.h"
#include "coop/element/death_seam.h"
#include "coop/element/identity_destroy.h"  // RetireMirror
#include "coop/element/mirror_managers.h"   // BuildingMirrors
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

namespace coop::building_lifecycle {
namespace {

namespace EL = coop::element;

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
    EL::BuildingMirrors().DrainAll();
    coop::building_adopt::Reset();
}

}  // namespace

void Install(coop::net::Session* session) {
    coop::building_session::Keep(session);
    coop::building_birth::Install();
    coop::building_inert::InstallWatches();
    coop::building_nail::InstallWatches();
    coop::building_apply::Install();
    coop::build_place::Install(session);
    if (!g_listening) {
        ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
        g_listening = true;
    }
    if (!g_subscribed) {
        if (EL::death_seam::Install()) {
            EL::death_seam::Subscribe(EL::ElementType::Building, &OnPieceEnd);
            g_subscribed = true;
        }
    }
}

void Tick() {
    coop::building_apply::Tick();
    coop::build_place::Tick();
    coop::building_adopt::Tick();
}

void OnSessionEnd() {
    coop::build_place::OnSessionEnd();
    coop::building_birth::Clear();
    coop::building_apply::Clear();
    coop::building_nail::Clear();
    const size_t rows = EL::BuildingMirrors().DrainAll();
    if (rows > 0) UE_LOGI("building_lifecycle: session end -- %zu piece row(s) dropped, the actors left as they are", rows);
}

}  // namespace coop::building_lifecycle
