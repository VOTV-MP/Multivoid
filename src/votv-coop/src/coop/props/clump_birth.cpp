// coop/props/clump_birth.cpp -- see coop/props/clump_birth.h.

#include "coop/props/clump_birth.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/player/level_visit.h"
#include "coop/props/host_spawn_watcher.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/trash_channel.h"
#include "coop/props/trash_roll.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/world_identity.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::clump_birth {
namespace {

namespace R  = ue_wrap::reflection;
namespace PT = coop::prop_element_tracker;

// The family's own bound on its queue, the watcher's own number for its prop queue. Past it a clump stays unbound, and
// the census takes it at its next pass: degraded, never lost.
constexpr size_t kMaxQueuedBirths = 128;
// The watcher's drain size for its own queue.
constexpr size_t kDrainPerTick = 8;

// How many drains a clump whose express sent nothing is retried at before it is said as a divergence.
constexpr uint8_t kMaxExpressTries = 3;

struct Queued {
    ue_wrap::CachedObjRef ref;
    uint8_t               tries = 0;
};

std::vector<Queued> g_queue;                  // finished clump spawns, awaiting their drain
bool g_capSaid = false;                       // the queue's refusal said for this burst
size_t g_capRefused = 0;
bool g_divSaid = false;                       // the first divergence of this burst said; the rest are counted
size_t g_divFurther = 0;
bool g_listening = false;
dev::BirthFn g_birthObserver = nullptr;       // [dev] the drill's: told of each pileless clump at its finish

// The verdict per UClass, so the SuperStruct walk runs once per class. Kept only while the clump base is resolved: a
// verdict taken before it is not final.
std::unordered_map<void*, bool> g_classVerdict;

void OnWorldChange() noexcept {
    g_queue.clear();
    g_classVerdict.clear();
    g_capSaid = false;
    g_divSaid = false;
    g_divFurther = 0;
}

// The burst's divergences past the first, said once when it ends.
void SayDivergenceTally() {
    if (g_divFurther > 0)
        UE_LOGW("clump_birth: %zu further DIVERGENCE(s) in this burst, the census's next pass is their route", g_divFurther);
    g_divSaid = false;
    g_divFurther = 0;
}

bool IsClumpClass(void* cls) {
    if (!cls) return false;
    if (const auto it = g_classVerdict.find(cls); it != g_classVerdict.end()) return it->second;
    void* const base = ue_wrap::prop::GarbageClumpClass();
    const bool is = base && ue_wrap::prop::WalksToBase(cls, base);
    if (base) g_classVerdict.emplace(cls, is);
    return is;
}

// [dev] the red arm of clump_drill=rain_roll: the family takes no birth, so the census is the only route.
bool BirthOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::clump_birth_off);
    return off;
}

void OnBirth(void* actor) {
    if (!actor) return;
    // A visited map's own clump is that machine's and goes with the map (the watcher's prop filter says the same).
    if (coop::level_visit::InVisitedMap(actor)) return;
    // Born of a pile: its pile's id was moved onto it at the deferred spawn, and its birth is the pile's convert.
    if (PT::GetPropElementIdForActor(actor) != coop::element::kInvalidId) return;
    if (g_birthObserver) g_birthObserver(actor);   // [dev] before the red's refusal, so the census route is timed from here
    if (BirthOff()) return;
    if (g_queue.size() >= kMaxQueuedBirths) {
        ++g_capRefused;
        if (!g_capSaid) {
            g_capSaid = true;
            UE_LOGW("clump_birth: %zu births queued -- clump %p stays unbound and the census expresses it at its next "
                    "pass (said once per burst)", kMaxQueuedBirths, actor);
        }
        return;
    }
    g_queue.emplace_back().ref.Set(actor);
}

void OnDrain(coop::net::Session* /*session*/) {
    UE_ASSERT_GAME_THREAD("clump_birth::OnDrain");
    if (g_queue.empty()) { g_capSaid = false; SayDivergenceTally(); return; }
    const size_t take = g_queue.size() < kDrainPerTick ? g_queue.size() : kDrainPerTick;
    size_t kept = 0;   // the drained prefix compacts in place: an entry whose express sent nothing stays for a retry
    for (size_t i = 0; i < take; ++i) {
        void* const actor = g_queue[i].ref.Get();
        if (!actor) continue;   // dead before its drain: nothing was minted and nothing is sent
        coop::element::ElementId eid = PT::GetPropElementIdForActor(actor);
        if (eid == coop::element::kInvalidId) {
            PT::MarkPropElement(actor, L"", R::ClassNameOf(actor), PT::EnrollSource::kExpressSeam);
            eid = PT::GetPropElementIdForActor(actor);
        }
        if (eid == coop::element::kInvalidId) continue;   // no id could be had: the census's
        // A clump that already has a generation was expressed in this frame by the census, with its spawn. One that is
        // bound with none (a seed walk's mark) was never expressed: ExpressIncrementalSpawn sends its spawn and its
        // generation together.
        if (coop::trash_channel::CtxForEid(eid) == 0 && !coop::prop_snapshot::ExpressIncrementalSpawn(actor)) {
            if (++g_queue[i].tries < kMaxExpressTries) {
                if (kept != i) g_queue[kept] = std::move(g_queue[i]);
                ++kept;
            } else {
                if (!g_divSaid) {
                    g_divSaid = true;
                    UE_LOGW("clump_birth: DIVERGENCE eid=%u clump %p bound, no PropSpawn after %u tries -- the census's "
                            "next pass is its only route (said once per burst)", static_cast<unsigned>(eid), actor,
                            static_cast<unsigned>(kMaxExpressTries));
                } else {
                    ++g_divFurther;
                }
            }
            continue;
        }
        coop::trash_roll::NoteBorn(actor, "birth");
    }
    g_queue.erase(g_queue.begin() + static_cast<std::ptrdiff_t>(kept),
                  g_queue.begin() + static_cast<std::ptrdiff_t>(take));
    if (kept == 0) SayDivergenceTally();   // nothing is left to retry: this burst's divergences are all in
}

}  // namespace

void Install() {
    coop::host_spawn_watcher::RegisterFamily(&IsClumpClass, &OnBirth, &OnDrain);
    if (!g_listening) {
        ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
        g_listening = true;
    }
}

namespace dev {
void SetBirthObserver(BirthFn fn) { g_birthObserver = fn; }
}  // namespace dev

void OnDisconnect() {
    if (g_capRefused > 0)
        UE_LOGI("clump_birth: session tally -- %zu birth(s) refused at the queue's cap (the census took them)",
                g_capRefused);
    g_capRefused = 0;
    OnWorldChange();
}

}  // namespace coop::clump_birth
