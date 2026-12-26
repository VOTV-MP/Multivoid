// coop/creatures/erie_sync.cpp -- see coop/creatures/erie_sync.h.

#include "coop/creatures/erie_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the Erie drill's join red
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/session/host_world_settle.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor
#include "ue_wrap/world/world_instances.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace coop::erie_sync {
namespace {

namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;

std::atomic<N::Session*> g_session{nullptr};
bool g_standingEnrolled = false;   // HOST: this session's standing Eries are on the world-actor lane

bool IsClient() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == N::Role::Client;
}

// The Erie drill's join red: a joiner keeps the Erie actors its own save load made.
bool TwinKeep() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::erie_twin_keep);
    return s;
}

// The Erie drill's saved red: the standing ones are not enrolled.
bool WalkOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::erie_walk_off);
    return s;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId e = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
}

// The Erie family's actors that stand in a world (exact classes): the living Erie's three forms, their three drags, the
// chop and the rise. `twin`: the game's save load makes it on every machine; a chop is not saved (ignoreSave).
struct Standing { const wchar_t* cls; bool twin; };
constexpr Standing kStanding[] = {
    {L"eriePlushLive_C", true}, {L"eriePlushLive_evil_C", true}, {L"eriePlushLive_good_C", true},
    {L"erieDrag_C", true},      {L"erieDrag_evil_C", true},      {L"erieDrag_good_C", true},
    {L"erieChop_C", false},     {L"erieRise_C", true}};
template <class F>
void ForEachStanding(F&& fn) {
    for (const Standing& row : kStanding) {
        void* found[64];
        const int n = ue_wrap::world_instances::Find(row.cls, found, 64);
        for (int i = 0; i < n; ++i) fn(found[i], row.twin);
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
    if (WalkOff()) {
        UE_LOGI("erie_sync: erie_walk_off -- the standing Erie actors are not enrolled");
        return;
    }
    int enrolled = 0;
    ForEachStanding([&](void* a, bool) { enrolled += !EidOf(a) && coop::world_actor_sync::HostEnroll(a) ? 1 : 0; });
    if (enrolled) UE_LOGI("erie_sync: HOST %d standing Erie actor(s) enrolled on the world-actor lane", enrolled);
}

void OnJoinSnapshotComplete() {
    if (!IsClient()) return;
    // Every one of the host's world is a mirror by now; a saved one no element names is this client's own save load's twin.
    std::vector<void*> twins;
    ForEachStanding([&](void* a, bool twin) { if (twin && !EidOf(a)) twins.push_back(a); });
    if (twins.empty()) return;
    if (TwinKeep()) {
        UE_LOGI("erie_sync: erie_twin_keep -- this joiner keeps %zu Erie actor(s) of its own save load", twins.size());
        return;
    }
    for (void* a : twins) E::DestroyActor(a);
    UE_LOGI("erie_sync: CLIENT %zu Erie actor(s) of this joiner's own save load retired: the host's are its mirrors",
            twins.size());
}

void OnDisconnect() {
    g_standingEnrolled = false;
    g_session.store(nullptr, std::memory_order_release);
}

namespace dev {

void WalkAgain() { g_standingEnrolled = false; }
bool Walked() { return g_standingEnrolled; }

}  // namespace dev

}  // namespace coop::erie_sync
