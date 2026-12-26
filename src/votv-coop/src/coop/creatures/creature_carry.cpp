// coop/creatures/creature_carry.cpp -- see coop/creatures/creature_carry.h.

#include "coop/creatures/creature_carry.h"

#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/net/session.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstddef>
#include <vector>

namespace coop::creature_carry {
namespace {

namespace PD = coop::prop_drive_host;
namespace EL = coop::element;

std::atomic<coop::net::Session*> g_session{nullptr};

// What a creature of the host's carries, one a creature.
struct Carried {
    ue_wrap::CachedObjRef creature;
    ue_wrap::CachedObjRef prop;
    StillHas              stillHas = nullptr;
    bool                  claimed = false;
};
std::vector<Carried> g_carried;

coop::net::Session* Running() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

// Drop the carried record at `i`, letting its stream coast to where the thing comes to rest.
void Forget(size_t i) {
    const Carried& c = g_carried[i];
    if (c.claimed) {
        if (void* const prop = c.prop.Get()) PD::Release(prop);
        UE_LOGI("creature_carry: the thing an ariral carried is let go");
    }
    g_carried.erase(g_carried.begin() + static_cast<std::ptrdiff_t>(i));
}

// A creature of the host's ended: the thing it carried is let go. No run of its graph follows to say so: the
// following Ariral's ReceiveDestroyed lets go of the thing and leaves its `throwingProp` set.
void OnNpcEnd(const EL::death_seam::Death& death) {
    UE_ASSERT_GAME_THREAD("creature_carry::OnNpcEnd");
    if (death.mirror) return;
    for (size_t i = g_carried.size(); i-- > 0;)
        if (g_carried[i].creature.Raw() == death.actor && g_carried[i].creature.Idx() == death.actorIndex) Forget(i);
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("creature_carry::Install");
    g_session.store(session, std::memory_order_release);
    static bool s_registered = false;
    if (s_registered) return;
    s_registered = true;
    EL::death_seam::Subscribe(EL::ElementType::Npc, &OnNpcEnd);
}

void Took(void* creature, void* prop, StillHas stillHas) {
    for (size_t i = 0; i < g_carried.size(); ++i) {
        if (!g_carried[i].creature.Is(creature)) continue;
        Forget(i);
        break;
    }
    Carried c;
    c.creature.Set(creature);
    c.prop.Set(prop);
    c.stillHas = stillHas;
    g_carried.push_back(c);
}

// The record goes once the creature has the thing no longer: thrown, eaten or let go of.
void Recheck(void* creature) {
    for (size_t i = 0; i < g_carried.size(); ++i) {
        const Carried& c = g_carried[i];
        if (!c.creature.Is(creature)) continue;
        if (c.stillHas(creature, c.prop.Raw()) == Has::No) Forget(i);
        return;
    }
}

// Each carried thing is claimed once it can be, and again after a player who took it has let it go, while its creature
// still has it. A thing destroyed (pocketed, eaten) takes its record with it.
void Tick() {
    UE_ASSERT_GAME_THREAD("creature_carry::Tick");
    if (g_carried.empty()) return;
    coop::net::Session* const s = Running();
    if (!s || s->role() != coop::net::Role::Host) return;
    for (size_t i = g_carried.size(); i-- > 0;) {
        Carried& c = g_carried[i];
        void* const creature = c.creature.Get();
        void* const prop = c.prop.Get();
        if (!creature || !prop) {
            Forget(i);
            continue;
        }
        if (PD::InAHand(prop) || (c.claimed && PD::IsDriven(prop))) continue;
        // A thing the host's own hand has just dropped has no element id until the next pump tick.
        const EL::ElementId eid = coop::prop_element_tracker::GetPropElementIdForActor(prop);
        if (eid == EL::kInvalidId || eid == 0u) continue;
        if (c.stillHas(creature, prop) != Has::Yes) {
            Forget(i);
            continue;
        }
        PD::Claim(prop, "an ariral's hand");
        if (!PD::IsDriven(prop) || c.claimed) continue;
        c.claimed = true;
        UE_LOGI("creature_carry: the thing an ariral carries is claimed for the stream");
    }
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    UE_ASSERT_GAME_THREAD("creature_carry::OnDisconnect");
    if (edge == coop::subsystems::DisconnectEdge::SessionEnd) g_carried.clear();
}

}  // namespace coop::creature_carry
