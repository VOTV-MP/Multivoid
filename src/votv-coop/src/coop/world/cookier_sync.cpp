// coop/world/cookier_sync.cpp -- see coop/world/cookier_sync.h.
//
// 0.9.0n cookier_C (a Character): Run and runTrigger, once per level load, set `walkto` from `walkpath`, show `staticmesh`,
// set the event, enable the tick and AI-move to the point. Each move's end, reached (OnSuccess) or not (OnFail), runs the
// same graph: `ind` + 1, then the next point, or past the last one the mesh hidden and, a second on, the notes and gifts
// dropped. The tick drops a cookie every 3 m once `candrop` is set, and plays a step every 2 m. Its save entry keeps
// `walking`, `ind` and the path, and loadTriggerData calls Run when `walking` was set.

#include "coop/world/cookier_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/puppet.h"  // DisableMovementTick
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>

namespace coop::cookier_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowRun, "cookier_sync", L"cookier_C", L"Run", Declared);
UE_FACT_FN(kRowRunTrigger, "cookier_sync", L"cookier_C", L"runTrigger", Declared);
UE_FACT_FN(kRowReached, "cookier_sync", L"cookier_C", L"OnSuccess_F2065A824C5947295CDFD3A28F161E58", Declared);
UE_FACT_FN(kRowNotReached, "cookier_sync", L"cookier_C", L"OnFail_F2065A824C5947295CDFD3A28F161E58", Declared);
constexpr int kTagWalk = 0x434B5257;  // 'CKRW'

std::atomic<N::Session*> g_session{nullptr};

bool IsCookier(void* o) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), kCookierClass); }

void* Mesh(void* cookier) {
    static R::InstanceOffset s_mesh(L"staticmesh");
    const int32_t off = s_mesh.Of(cookier);
    void* const m = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(cookier) + off) : nullptr;
    return m && R::IsLive(m) ? m : nullptr;
}

// HOST, alone or not: after a run or a move's end the Cookier is on the lane while its mesh is on, and off it after. Both
// calls answer a repeat with nothing done.
void OnWalkPost(const sg::Call& c) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    static const bool s_off = coop::config::ResolveEnum(::coop::config_registry::rows::cookier_red) == "walk";
    if (s_off || c.tag != kTagWalk || !s || !s->running() || s->role() != N::Role::Host || !IsCookier(c.object)) return;
    if (Shown(c.object)) {
        const unsigned eid = coop::world_actor_sync::HostEnrollExSpawn(c.object);
        static unsigned s_said = 0;
        if (eid && eid != s_said) {
            s_said = eid;
            UE_LOGI("cookier: the host's Cookier walks -- eid %u", eid);
        }
    } else if (coop::world_actor_sync::HostRelease(c.object)) {
        UE_LOGI("cookier: the host's Cookier ended its walk -- its copies end");
    }
}

}  // namespace

bool Shown(void* cookier) {
    bool v = false;
    void* const m = cookier ? Mesh(cookier) : nullptr;
    return m && E::ReadComponentVisible(m, v) && v;
}

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_tried = false;
    if (s_tried) return;
    s_tried = true;
    bool ok = true;
    for (const auto* row : {&kRowRun, &kRowRunTrigger, &kRowReached, &kRowNotReached})
        ok = sg::WatchName(*row, kTagWalk, nullptr, &OnWalkPost) && ok;
    if (!ok) UE_LOGE("cookier: the gate refused a watch on the Cookier's walk -- clients may see its cookies alone");
}

void OnMirrorMaterialized(void* actor) {
    if (!IsCookier(actor)) return;
    ue_wrap::puppet::DisableMovementTick(actor);  // a Character, moved by the host's poses alone
    void* const m = Mesh(actor);
    const bool shown = m && E::SetComponentVisible(m, true, false);
    // Its tick plays the steps and drops the cookies; the drop is the host's.
    int32_t off = -1;
    uint8_t mask = 0;
    const bool found = R::FindBoolProperty(R::ClassOf(actor), L"candrop", off, mask) && off >= 0;
    if (found) {
        static_cast<uint8_t*>(actor)[off] &= static_cast<uint8_t>(~mask);
        E::SetActorTickEnabled(actor, true);
    }
    UE_LOGI("cookier: the host's Cookier walks -- its copy shown (ok=%d), its steps on (ok=%d)", shown ? 1 : 0, found ? 1 : 0);
}

}  // namespace coop::cookier_sync
