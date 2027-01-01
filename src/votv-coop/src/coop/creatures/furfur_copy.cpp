// coop/creatures/furfur_copy.cpp -- see coop/creatures/furfur_copy.h.

#include "coop/creatures/furfur_copy.h"

#include "coop/creatures/furfur_dream.h"
#include "coop/creatures/furfur_gaze.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <unordered_map>

namespace coop::furfur_copy {
namespace {

namespace N = coop::net;
namespace EL = coop::element;
namespace F = ue_wrap::furfur;
namespace R = ue_wrap::reflection;

bool g_appearing = false;  // the host's showing is running a copy's `appear`
DevStates g_told;

// The copies this lane has set fading: one of them still drawn is on its way out, and a new showing starts it again.
std::unordered_map<void*, R::SlotId> g_fading;

// A state whose copy is not here yet. `overShown`: its vanishing replaced a showing nobody saw. Capped: a host that
// names copies that never come costs the oldest.
constexpr size_t kMaxPending = 16;
struct Pending {
    N::FurfurStatePayload p;
    bool overShown = false;
    uint32_t order = 0;  // when its newest state came
};
std::unordered_map<uint32_t, Pending> g_pending;  // by eid
uint32_t g_order = 0;

void MakeRoom() {
    if (g_pending.size() < kMaxPending) return;
    auto oldest = g_pending.begin();
    for (auto it = g_pending.begin(); it != g_pending.end(); ++it)
        if (it->second.order < oldest->second.order) oldest = it;
    g_pending.erase(oldest);
}

bool Fading(void* furfur) {
    const auto it = g_fading.find(furfur);
    if (it == g_fading.end()) return false;
    if (R::IsLiveAt(furfur, it->second) && !F::IsHidden(furfur)) return true;
    g_fading.erase(it);
    return false;
}

void Apply(void* f, const N::FurfurStatePayload& p) {
    coop::furfur_gaze::LookAt(f, p.slot);
    F::ShowTo(f, coop::players::Registry::Get().Local());  // its mesh draws for its owner alone
    const ue_wrap::FVector at{p.x, p.y, p.z};
    if (p.shown) {
        if (!F::IsHidden(f) && !Fading(f)) {  // it shows already: only where it stands
            ue_wrap::engine::SetActorLocation(f, at);
            ue_wrap::engine::SetActorRotation(f, ue_wrap::FRotator{0.f, p.yaw, 0.f});
            return;
        }
        g_fading.erase(f);
        g_appearing = true;
        const bool ran = F::AppearAt(f, at, p.yaw);
        g_appearing = false;
        UE_LOGI("furfur_copy: the Furfur eid=%u that haunts slot %u shows at %.0f %.0f %.0f (ran %d)", p.eid, p.slot,
                p.x, p.y, p.z, ran ? 1 : 0);
        return;
    }
    if (F::IsHidden(f)) {  // one that never appeared here (a toilet's): placed and drawn to be faded
        ue_wrap::engine::SetActorLocation(f, at);
        ue_wrap::engine::SetActorRotation(f, ue_wrap::FRotator{0.f, p.yaw, 0.f});
        ue_wrap::engine::SetActorHiddenInGame(f, false);
    }
    if (Fading(f)) return;
    const bool faded = F::Fade(f);
    if (faded) g_fading[f] = R::SlotOf(f);
    UE_LOGI("furfur_copy: the Furfur eid=%u that haunts slot %u vanishes, seen by it %u (faded %d)", p.eid, p.slot,
            p.seen, faded ? 1 : 0);
}

}  // namespace

bool RefusesOwn(void* furfur, bool appear) {
    if (appear && g_appearing) return false;
    const bool mirror = coop::world_actor_sync::IsMirroredActor(furfur) ||
                        coop::world_actor_sync::MaterializingActor() == furfur;
    if (!mirror && F::IsOneTime(furfur)) return false;
    static bool s_saidMap = false;
    if (!mirror && !s_saidMap) {
        s_saidMap = true;
        UE_LOGI("furfur_copy: the map's own Furfur %p on this guest: its own move and appear are refused", furfur);
    }
    return true;
}

void OnState(const N::FurfurStatePayload& p) {
    if (p.shown) ++g_told.shows;
    else g_told = DevStates{g_told.shows, g_told.vanishes + 1, p.slot, p.seen != 0};
    // The nightmare is the haunted player's alone, and rests on the word, not on the copy.
    if (!p.shown && p.seen && p.slot == coop::players::Registry::Get().LocalPeerId())
        coop::furfur_dream::Note(ue_wrap::FVector{p.x, p.y, p.z});
    void* const f = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::WorldActor);
    if (f && F::IsFurfur(f)) {
        g_pending.erase(p.eid);
        Apply(f, p);
        return;
    }
    const auto it = g_pending.find(p.eid);
    const bool overShown = !p.shown && it != g_pending.end() && (it->second.p.shown || it->second.overShown);
    if (it == g_pending.end()) MakeRoom();
    g_pending[p.eid] = Pending{p, overShown, ++g_order};
}

void OnMirrorMaterialized(uint32_t eid, void* actor) {
    const auto it = g_pending.find(eid);
    if (it == g_pending.end() || !F::IsFurfur(actor)) return;
    const Pending waiting = it->second;
    g_pending.erase(it);
    // A vanishing of a showing this copy never had is dropped; one with no showing before it (a toilet's) runs.
    if (!waiting.overShown) Apply(actor, waiting.p);
}

void OnMirrorEnded(uint32_t eid) { g_pending.erase(eid); }

void OnDisconnect() {
    g_pending.clear();
    g_fading.clear();
    g_appearing = false;
    g_told = DevStates{};
}

DevStates DevRead() { return g_told; }

}  // namespace coop::furfur_copy
