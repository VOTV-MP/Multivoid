// coop/creatures/furfur_gaze.cpp -- see coop/creatures/furfur_gaze.h.

#include "coop/creatures/furfur_gaze.h"

#include "coop/creatures/served_player.h"
#include "coop/creatures/walker_graph.h"  // FindCalls: a native's call ends in an event graph
#include "coop/dev/furfur_red.h"         // [dev] reds
#include "coop/net/net_clock.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

UE_FACT_FN(kRowRendered, "furfur_gaze", L"Actor", L"WasRecentlyRendered", Declared);

namespace coop::furfur_gaze {
namespace {

namespace F = ue_wrap::furfur;
namespace RD = coop::dev::furfur_red;
namespace R = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace UH = ue_wrap::ufunction_hook;

constexpr float    kViewCos = 0.5f;  // the cosine of the 60 degrees
constexpr uint64_t kViewMs = 500;

struct Watched {
    ue_wrap::CachedObjRef furfur;
    uint8_t slot = 0;
    uint64_t sawMs = 0;  // the last time the guest's aim was on it, 0 for never
};
std::unordered_map<void*, Watched> g_watched;

struct SensTally {  // the drill's read: each watched showing's `sens` answers
    uint32_t answers = 0;
    bool last = false;
};
std::unordered_map<void*, SensTally> g_sens;

void* g_rendered = nullptr;  // the native, once hooked
bool g_refused = false;      // the hook or the graph's reads are not there, for this process
void* g_graph = nullptr;     // the graph whose ends are below
int32_t g_sensEnd = -1, g_vanishEnd = -1;
bool g_armed = false;

void OnRenderedPost(void* context, void* source, void* result);

// The graph's four reads of the native, told by where each ends: the first in the graph is `sens`, the last is
// `disappear`.
bool FindReads(void* graph) {
    if (graph == g_graph) return true;
    coop::walker_graph::Calls calls;
    if (!coop::walker_graph::FindCalls(graph, g_rendered, calls) || calls.found != coop::walker_graph::kMaxCalls) {
        g_refused = true;
        UE_LOGE("furfur_gaze: the Furfur's graph does not hold the four rendered reads this build has (%d found) -- no "
                "guest is haunted", calls.found);
        return false;
    }
    std::sort(calls.ends, calls.ends + coop::walker_graph::kMaxCalls);
    g_graph = graph;
    g_sensEnd = calls.ends[0];
    g_vanishEnd = calls.ends[coop::walker_graph::kMaxCalls - 1];
    UE_LOGI("furfur_gaze: the graph's sens read ends at %d and its disappear read at %d", g_sensEnd, g_vanishEnd);
    return true;
}

// Whether the guest in `w` has its aim on the Furfur right now.
bool InView(Watched& w, void* furfur) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(w.slot);
    ue_wrap::FVector eye{}, at{};
    if (!rp || !rp->valid() || !rp->HasPose() || !rp->TryGetEyePosition(eye) || !F::ViewPoint(furfur, at)) return false;
    const float dx = at.X - eye.X, dy = at.Y - eye.Y, dz = at.Z - eye.Z;
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d < 1.f) return true;
    const ue_wrap::FVector aim = rp->GetLatestAimDirection();
    return (aim.X * dx + aim.Y * dy + aim.Z * dz) / d > kViewCos;
}

bool Sample(Watched& w, void* furfur) {
    const uint64_t now = coop::net::NowMs();
    if (InView(w, furfur)) w.sawMs = now;
    return w.sawMs != 0 && now - w.sawMs <= kViewMs;
}

void Arm() {
    const bool want = !g_watched.empty();
    if (!g_rendered || g_armed == want) return;
    if (UH::SetArmed(g_rendered, &OnRenderedPost, want)) g_armed = want;
}

void OnRenderedPost(void* /*context*/, void* source, void* /*result*/) {
    const UH::CallerFrame frame = UH::CurrentCallerFrame();
    if (!g_graph || frame.function != g_graph) return;
    const bool sens = frame.codeOffset == g_sensEnd;
    if (!sens && frame.codeOffset != g_vanishEnd) return;
    const auto it = g_watched.find(source);
    if (it == g_watched.end() || !it->second.furfur.Is(source)) return;
    auto* const answer = static_cast<uint8_t*>(UH::CurrentResult());
    if (!answer) return;
    if (!sens) {
        *answer = RD::Is(RD::Red::DreamAll) ? 1 : 0;
        return;
    }
    if (!RD::Is(RD::Red::GazeOff)) *answer = Sample(it->second, source) ? 1 : 0;
    SensTally& t = g_sens[source];
    ++t.answers;
    t.last = *answer != 0;
}

}  // namespace

bool CanServe(void* furfur) {
    if (g_refused) return false;
    if (!g_rendered) {
        const ue_wrap::facts::Resolved rendered = ue_wrap::facts::Resolve(kRowRendered);
        if (!rendered || !UH::InstallPostHook(rendered, &OnRenderedPost, /*armed=*/false)) {
            g_refused = true;
            UE_LOGE("furfur_gaze: the rendered check did not hook -- no guest is haunted");
            return false;
        }
        g_rendered = rendered.Fn();
    }
    void* const graph = F::Graph(furfur);
    return graph && FindReads(graph);
}

void Watch(void* furfur, uint8_t slot) {
    if (!CanServe(furfur)) return;
    Watched& w = g_watched[furfur];
    w.furfur.Set(furfur);
    w.slot = slot;
    w.sawMs = 0;
    g_sens[furfur] = SensTally{};
    Arm();
}

void Drop(void* furfur) {
    if (g_watched.erase(furfur)) Arm();
}

bool Sees(void* furfur) {
    const auto it = g_watched.find(furfur);
    return it != g_watched.end() && it->second.furfur.Is(furfur) && Sample(it->second, furfur);
}

void Tick() {
    if (g_watched.empty()) return;
    for (auto it = g_watched.begin(); it != g_watched.end();) {
        if (!it->second.furfur.Alive()) {
            it = g_watched.erase(it);
            continue;
        }
        Sample(it->second, it->first);
        ++it;
    }
    Arm();
}

bool Armed() { return g_armed; }

void LookAt(void* furfur, uint8_t slot) {
    void* const anim = F::AnimOf(furfur);
    if (!anim) return;
    if (slot == coop::players::Registry::Get().LocalPeerId() || RD::Is(RD::Red::LookOff)) SP::Unlook(anim);
    else SP::Look(anim, slot, SP::kPlayerPawn | SP::kPlayerCamera);
}

void Clear() {
    g_watched.clear();
    g_sens.clear();
    Arm();
}

bool DevSens(void* furfur, uint32_t& answers, bool& last) {
    const auto it = g_sens.find(furfur);
    if (it == g_sens.end()) return false;
    answers = it->second.answers;
    last = it->second.last;
    return true;
}

}  // namespace coop::furfur_gaze
