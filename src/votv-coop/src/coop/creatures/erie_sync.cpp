// coop/creatures/erie_sync.cpp -- see coop/creatures/erie_sync.h.

#include "coop/creatures/erie_sync.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/session/host_world_settle.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/world/world_instances.h"

#include <atomic>
#include <cstdint>

namespace coop::erie_sync {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;

std::atomic<N::Session*> g_session{nullptr};
bool g_standingEnrolled = false;   // HOST: this session's standing Erie actors are on the world-actor lane

uint32_t EidOf(void* actor) {
    const EL::ElementId e = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
}

// The family's world actors that stand in a world (exact classes): the three drags, the chop and the rise. The living
// Erie is a creature, so its standing ones are the creature lane's (coop/creatures/npc_world_enum).
constexpr const wchar_t* kStanding[] = {L"erieDrag_C", L"erieDrag_evil_C", L"erieDrag_good_C", L"erieChop_C",
                                        L"erieRise_C"};
template <class F>
void ForEachStanding(F&& fn) {
    for (const wchar_t* cls : kStanding) {
        void* found[64];
        const int n = ue_wrap::world_instances::Find(cls, found, 64);
        for (int i = 0; i < n; ++i) fn(found[i]);
    }
}

}  // namespace

void Install(N::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != N::Role::Host) return;
    // What stood before the session (the save's, or born before hosting) was never seen by the catch: it is enrolled once,
    // so a joiner gets it in its snapshot as it gets every one born after.
    // It waits for the host's world to settle: a world still coming up has not borne all a save load makes, and the walk
    // never runs again, so what it missed would be on no guest. A guest's join capture waits for the same settle.
    if (g_standingEnrolled || !coop::world_actor_sync::IsInstalled() || !coop::host_world_settle::Settled()) return;
    g_standingEnrolled = true;
    int enrolled = 0;
    ForEachStanding([&](void* a) { enrolled += !EidOf(a) && coop::world_actor_sync::HostEnroll(a) ? 1 : 0; });
    if (enrolled) UE_LOGI("erie_sync: HOST %d standing Erie actor(s) enrolled on the world-actor lane", enrolled);
}

void OnDisconnect() {
    g_standingEnrolled = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::erie_sync
