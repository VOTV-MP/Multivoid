// coop/shots/shot_effect.cpp -- see coop/shots/shot_effect.h.

#include "coop/shots/shot_effect.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_cue.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/component_template.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::shots::effect {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace SG = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;
namespace CT = ue_wrap::component_template;
using ue_wrap::FVector;

// The native call every AddComponent node of a Blueprint makes, and the cookinator's own `fired`.
UE_FACT_FN(kRowAddComponent, "shots", L"Actor", L"AddComponent", Declared);
UE_FACT_FN(kRowCookFired, "shots", L"prop_cookinator_C", L"fired", Declared);
constexpr int kTagCook = 0x53484346;  // 'SHCF'

constexpr uint64_t kResolveRetryMs  = 1000;
constexpr int      kMaxResolveTries = 30;
constexpr uint32_t kSaidCap         = 20;

std::atomic<coop::net::Session*> g_session{nullptr};

void*   g_addFn = nullptr;            // Actor.AddComponent's UFunction
int32_t g_offTemplateName = -1, g_offTemplateContext = -1;
bool    g_preLive = false, g_preGaveUp = false;
bool    g_cookRegistered = false, g_cookLive = false, g_cookGaveUp = false;
int     g_preTries = 0, g_cookTries = 0, g_cookRounds = 0;
uint64_t g_nextTryMs = 0;

// The window one body of an effect row's item opens.
struct Window {
    bool        open = false;
    const Row*  row = nullptr;
    void*       bodyFn = nullptr;
};
Window g_win;

uint32_t g_refusedSaid = 0, g_appliedSaid = 0;

// The class each row's item is, found once: a pointer compare against a frame's class and its parents.
void* RowClass(const Row& row) {
    static void* s_cls[kRowCount] = {};
    void*& c = s_cls[RowIndex(row)];
    if (!c) c = R::FindClass(row.heldClass);
    return c;
}

bool FrameIsRowItem(void* frameFunction, const Row& row) {
    void* const owner = frameFunction ? R::OuterOf(frameFunction) : nullptr;
    void* cls = RowClass(row);
    return owner && cls && R::IsDescendantOfAny(owner, &cls, 1);
}

LaneCounters& Counters() { return detail::MutCounters(); }

void NoteRefused(const Row& row, const char* what) {
    LaneCounters& lane = Counters();
    ++lane.effectRefused;
    if (row.id < kRowIdSpace) ++lane.effectRefusedBy[row.id];
    if (g_refusedSaid >= kSaidCap) return;
    ++g_refusedSaid;
    UE_LOGI("shots: effect refused row=%u (%s)", static_cast<unsigned>(row.id), what);
}

// The native pre hook on Actor.AddComponent, armed only while an AddComponent row's body runs (Open). It refuses what the call
// MEANS: an add made from a frame of the row's item whose template is the row's component class. Any other add runs.
SG::Verdict OnAddPre(void* context, void* /*source*/, const uint8_t* parms) {
    if (!g_win.open || !g_win.row || !g_win.row->effect || g_win.row->effect->kind != EffectKind::AddComponent) return SG::Verdict::Run;
    const Row&        row = *g_win.row;
    const EffectSpec& e   = *row.effect;
    const UH::CallerFrame frame = UH::CurrentCallerFrame();
    if (!FrameIsRowItem(frame.function, row)) return SG::Verdict::Run;
    R::FName want{};
    void*    templateContext = nullptr;
    std::memcpy(&want, parms + g_offTemplateName, sizeof(want));
    std::memcpy(&templateContext, parms + g_offTemplateContext, sizeof(templateContext));
    void* const tmpl = CT::Find(templateContext && R::IsLive(templateContext) ? templateContext : context, want);
    if (!tmpl) {
        ++Counters().effectUnresolved;
        UE_LOGW("shots: the template '%ls' of an add from a body of row %u did not resolve", R::ToString(want).c_str(),
                static_cast<unsigned>(row.id));
        return SG::Verdict::Run;
    }
    if (R::ClassNameOf(tmpl) != e.componentClass) return SG::Verdict::Run;
    if (RefuseOff()) {
        ++Counters().effectRefuseRan;
        return SG::Verdict::Run;
    }
    NoteRefused(row, "its add of the item's own component");
    return SG::Verdict::Cancel;
}

// The cookinator's `fired` while its left use runs: the cook is the host's.
SG::Verdict OnFiredPre(const SG::Call&) {
    if (!g_win.open || !g_win.row || !g_win.row->effect || g_win.row->effect->kind != EffectKind::Cook) return SG::Verdict::Run;
    if (RefuseOff()) {
        ++Counters().effectRefuseRan;
        return SG::Verdict::Run;
    }
    NoteRefused(*g_win.row, "its cook");
    return SG::Verdict::Cancel;
}

// ---- the host's effect ----

// The hit actor's root component's collision object type (ECollisionChannel as a byte), or -1 when it does not read.
int RootCollisionType(void* actor) {
    void* const root = E::RootComponentOf(actor);
    ue_wrap::ParamFrame f(root ? R::FindDispatchFunctionCached(R::ClassOf(root), L"GetCollisionObjectType") : nullptr);
    return f.valid() && ue_wrap::Call(root, f) ? static_cast<int>(f.Get<uint8_t>(L"ReturnValue")) : -1;
}

// Whether the hit actor, struck at `component`, passes the row's gate: what the Blueprint's own nodes ask of it after its trace.
bool Gate(const EffectSpec& e, void* actor, void* component) {
    if (e.needsSimulating && !E::IsComponentSimulatingPhysics(component)) return false;
    if (e.rootTypes) {
        const int type = RootCollisionType(actor);
        if (type < 0 || type > 15 || !((e.rootTypes >> type) & 1u)) return false;
    }
    if (e.hitClass && !coop::hand_item::ClassNameIsA(R::ClassNameOf(actor), e.hitClass)) return false;
    // An add that makes a component the actor already holds is the Blueprint's own early return.
    if (e.kind == EffectKind::AddComponent && CT::Has(actor, e.componentClass) != CT::Presence::Absent) return false;
    return true;
}

// ---- the look, where the component is not made ----

// A look in its span: the particle system component the emitter made, deactivated when its span ends (the component's own
// Blueprint deactivates its emitter at its end).
struct Look {
    ue_wrap::CachedObjRef emitter;
    uint64_t              endMs = 0;
};
constexpr size_t kMaxLooks = 16;
Look             g_looks[kMaxLooks];
uint32_t         g_lookSaid = 0;

// The bounds' centre of `component` in the component's own space, where the zero-g component attaches its emitter
// (comp_zerog.cpp: InverseTransformLocation(K2_GetComponentToWorld, GetComponentBounds' origin)). False when a call did not run.
bool BoundsCentreLocal(void* component, FVector& out) {
    ue_wrap::ParamFrame toWorld(R::FindDispatchFunctionCached(R::ClassOf(component), L"K2_GetComponentToWorld"));
    if (!toWorld.valid() || !ue_wrap::Call(component, toWorld)) return false;
    const ue_wrap::FTransform xf = toWorld.Get<ue_wrap::FTransform>(L"ReturnValue");
    void* const ksl = R::FindClassDefaultObject(L"KismetSystemLibrary");
    ue_wrap::ParamFrame bounds(ksl ? R::FindDispatchFunctionCached(R::ClassOf(ksl), L"GetComponentBounds") : nullptr);
    if (!bounds.valid() || !bounds.Set<void*>(L"Component", component) || !ue_wrap::Call(ksl, bounds)) return false;
    const FVector origin = bounds.Get<FVector>(L"Origin");
    void* const math = R::FindClassDefaultObject(L"KismetMathLibrary");
    ue_wrap::ParamFrame inverse(math ? R::FindDispatchFunctionCached(R::ClassOf(math), L"InverseTransformLocation") : nullptr);
    if (!inverse.valid() || !inverse.SetRaw(L"T", &xf, sizeof(xf)) || !inverse.Set<FVector>(L"Location", origin) ||
        !ue_wrap::Call(math, inverse))
        return false;
    out = inverse.Get<FVector>(L"ReturnValue");
    return true;
}

// GameplayStatics::SpawnEmitterAttached of the row's emitter on the copy's root, as comp_zerog's own Blueprint makes it.
void* SpawnLook(void* actor, const wchar_t* emitterPath) {
    void* const root = E::RootComponentOf(actor);
    void* const tmpl = ue_wrap::asset_load::LoadObjectByPath(emitterPath);
    void* const statics = R::FindClassDefaultObject(ue_wrap::profile::name::GameplayStaticsClass);
    FVector at{};
    if (!root || !tmpl || !statics || !BoundsCentreLocal(root, at)) return nullptr;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(statics), L"SpawnEmitterAttached"));
    if (!f.valid()) return nullptr;
    const ue_wrap::FRotator none{};
    const FVector one{1.f, 1.f, 1.f};
    f.Set<void*>(L"EmitterTemplate", tmpl);
    f.Set<void*>(L"AttachToComponent", root);
    f.SetRaw(L"Location", &at, sizeof(at));
    f.SetRaw(L"Rotation", &none, sizeof(none));
    f.SetRaw(L"Scale", &one, sizeof(one));
    f.Set<uint8_t>(L"LocationType", 0);   // EAttachLocation::KeepRelativeOffset
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);  // EPSCPoolMethod::None
    f.Set<bool>(L"bAutoActivate", true);
    return ue_wrap::Call(statics, f) ? f.Get<void*>(L"ReturnValue") : nullptr;
}

void DeactivateLooks(bool all) {
    const uint64_t now = coop::net::NowMs();
    for (Look& l : g_looks) {
        if (!l.emitter.Raw()) continue;
        if (!all && now < l.endMs) continue;
        if (void* const em = l.emitter.Get()) {
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(em), L"Deactivate"));
            if (f.valid()) ue_wrap::Call(em, f);
        }
        l.emitter.Reset();
    }
}

// HitActor->AddComponent(template, false, identity, <the item class's default object>, deferred), and FinishAddComponent when the
// node defers; the disintegrator writes its `force` between the two.
const char* AddComponentEffect(const EffectSpec& e, void* actor, const float dir[3]) {
    void* const context = CT::DefaultObjectOf(e.contextClass);
    if (!context) return "effect item class not loaded";
    bool ran = false;
    void* const comp = CT::Add(actor, e.templateName, context, e.deferred, ran);
    if (!ran) return "effect add did not run";
    if (!comp) return "effect add made no component";
    if (e.writesForce) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(comp), L"force");
        if (off >= 0) *reinterpret_cast<FVector*>(static_cast<uint8_t*>(comp) + off) = FVector{dir[0], dir[1], dir[2]};
    }
    if (e.deferred && !CT::Finish(actor, comp)) return "effect finish did not run";
    return nullptr;
}

// prop_cookingFood_C::cookItem, which is all the cookinator's `fired` does to what it hit.
const char* CookEffect(void* actor) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), L"cookItem"));
    return f.valid() && ue_wrap::Call(actor, f) ? nullptr : "cook did not run";
}

}  // namespace

bool RefuseOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_effect_refuse_off);
    return s;
}
bool ApplyOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_effect_apply_off);
    return s;
}

bool Ready() { return g_preLive && g_cookLive; }

void Install(coop::net::Session* s) {
    g_session.store(s, std::memory_order_release);
    const bool preSettled = g_preLive || g_preGaveUp, cookSettled = g_cookLive || g_cookGaveUp;
    if (preSettled && cookSettled) return;
    const uint64_t now = coop::net::NowMs();
    if (now < g_nextTryMs) return;
    g_nextTryMs = now + kResolveRetryMs;
    if (!preSettled) {
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowAddComponent);
        if (fn) {
            const int32_t name = R::FindParamOffset(fn.Fn(), L"TemplateName"), ctx = R::FindParamOffset(fn.Fn(), L"ComponentTemplateContext");
            if (name >= 0 && ctx >= 0 && UH::InstallPreHook(fn, &OnAddPre, /*armed=*/false)) {
                g_addFn = fn.Fn();
                g_offTemplateName = name;
                g_offTemplateContext = ctx;
                g_preLive = true;
                UE_LOGI("shots: the effect rows' pre hook on Actor.AddComponent is installed");
                return;
            }
        }
        if (++g_preTries >= kMaxResolveTries) {
            g_preGaveUp = true;
            UE_LOGE("shots: the effect rows' pre hook on Actor.AddComponent gave up after %d tries", kMaxResolveTries);
        }
    }
    if (!cookSettled) {
        if (!g_cookRegistered) {
            if (SG::WatchName(kRowCookFired, kTagCook, &OnFiredPre, nullptr)) {
                g_cookRegistered = true;
            } else if (++g_cookTries >= kMaxResolveTries) {
                g_cookGaveUp = true;
                UE_LOGE("shots: the cookinator's fired watch gave up: the script gate refused it %d times", kMaxResolveTries);
            }
        }
        if (g_cookRegistered) {
            SG::ResolvePendingNames();
            if (SG::NameWatchLive(kRowCookFired, kTagCook)) {
                g_cookLive = true;
                UE_LOGI("shots: the cookinator's fired watch is live");
            } else if (SG::NameWatchSettled(kRowCookFired, kTagCook)) {
                g_cookGaveUp = true;
                UE_LOGE("shots: the cookinator's fired watch gave up: it settled dead in the script gate");
            } else if (++g_cookRounds >= kMaxResolveTries) {
                g_cookGaveUp = true;
                UE_LOGE("shots: the cookinator's fired watch gave up: neither live nor settled after %d rounds", kMaxResolveTries);
            }
        }
    }
}

void Open(const Row& row, void* bodyFunction) {
    if (!row.effect) return;
    g_win = Window{true, &row, bodyFunction};
    if (row.effect->kind == EffectKind::AddComponent && g_preLive) UH::SetArmed(g_addFn, &OnAddPre, true);
}

void Close() {
    if (g_win.open && g_win.row && g_win.row->effect && g_win.row->effect->kind == EffectKind::AddComponent && g_preLive)
        UH::SetArmed(g_addFn, &OnAddPre, false);
    g_win = Window{};
}

// A body that ended without its post (an aborted one) leaves the window open: it is closed here, so a refusal is never armed
// outside a body of the item.
void Tick() {
    DeactivateLooks(/*all=*/false);
    if (!g_win.open) return;
    if (g_win.bodyFn && SG::IsBodyActive(g_win.bodyFn)) return;
    ++Counters().effectScopeLeaked;
    Close();
}

void OnDisconnect() {
    Close();
    DeactivateLooks(/*all=*/true);
    g_refusedSaid = g_appliedSaid = g_lookSaid = 0;
}

const char* Make(uint8_t slot, uint16_t seq, void* puppet, const Row& row, const float origin[3], const float dir[3]) {
    if (!row.effect) return "effect row without a spec";
    const EffectSpec& e = *row.effect;
    LaneCounters&     lane = Counters();
    if (ApplyOff()) {
        ++lane.effectApplyOff;
        return nullptr;
    }
    const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (!(len > 0.5f)) return "effect aim unreadable";
    const float unit[3] = {dir[0] / len, dir[1] / len, dir[2] / len};
    const FVector from{origin[0], origin[1], origin[2]};
    const FVector to{from.X + unit[0] * e.lengthCm, from.Y + unit[1] * e.lengthCm, from.Z + unit[2] * e.lengthCm};
    // The shooter and the item its mirror shows in its hand are out of the trace, as the Blueprint's own trace leaves its player and
    // its item out.
    void* ignore[2] = {puppet, coop::hand_item::MirrorActorForSlot(slot)};
    const int nIgnore = ignore[1] ? 2 : 1;
    ue_wrap::trace::Hit hit{};
    const bool traced = e.sphere ? ue_wrap::trace::SphereHitForObjects(puppet, from, to, e.radiusCm, e.objectTypes, e.nObjectTypes, ignore, nIgnore, &hit)
                                 : ue_wrap::trace::LineHitForObjects(puppet, from, to, e.objectTypes, e.nObjectTypes, ignore, nIgnore, &hit);
    if (!traced) return "effect trace unresolved";
    if (!hit.blocked || !hit.actor) {
        ++lane.effectNoTarget;
        return nullptr;
    }
    if (!Gate(e, hit.actor, hit.component)) {
        ++lane.effectGated;
        return nullptr;
    }
    const char* why = e.kind == EffectKind::Cook ? CookEffect(hit.actor) : AddComponentEffect(e, hit.actor, unit);
    if (why) return why;
    ++lane.effectApplied;
    if (row.id < kRowIdSpace) ++lane.effectAppliedBy[row.id];
    if (g_appliedSaid < kSaidCap) {
        ++g_appliedSaid;
        UE_LOGI("shots: effect applied slot=%u row=%u on %ls", static_cast<unsigned>(slot), static_cast<unsigned>(row.id),
                R::ClassNameOf(hit.actor).c_str());
    }
    // The component's look exists only where it is added: the near watchers and the shooter are told which prop.
    if (e.lookEmitter) {
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(hit.actor);
        if (eid == coop::element::kInvalidId)
            ++lane.effectLookNoTarget;
        else
            coop::shots::cue::SendEffect(slot, row, seq, static_cast<uint32_t>(eid), origin);
    }
    return nullptr;
}

const char* OnLook(const coop::net::ShotEffectPayload& p) {
    const Row* row = FindRow(p.row);
    if (!row || !row->effect || !row->effect->lookEmitter) return "ShotEffect row has no look";
    LaneCounters& lane = Counters();
    void* const actor = coop::element::LivePropActor(static_cast<coop::element::ElementId>(p.targetEid));
    if (!actor) {
        ++lane.effectLookDropped;
        return "ShotEffect target is not here";
    }
    // The copy's own gate: it simulates (a prop's mirror does) and holds none of the row's component yet. A copy that does not
    // pass is no place for the look.
    if (!Gate(*row->effect, actor, E::RootComponentOf(actor))) {
        ++lane.effectLookDropped;
        return "ShotEffect target does not take the look";
    }
    Look* place = nullptr;
    for (Look& l : g_looks)
        if (!l.emitter.Get()) {
            place = &l;
            break;
        }
    if (!place) {
        ++lane.effectLookDropped;
        return "ShotEffect looks at their cap";
    }
    void* const emitter = SpawnLook(actor, row->effect->lookEmitter);
    if (!emitter) {
        ++lane.effectLookDropped;
        return "ShotEffect look did not spawn";
    }
    place->emitter.Set(emitter);
    place->endMs = coop::net::NowMs() + row->effect->lookMs;
    ++lane.effectLookTaken;
    if (g_lookSaid < kSaidCap) {
        ++g_lookSaid;
        UE_LOGI("shots: effect look taken row=%u shooter=%u seq=%u target=%u", static_cast<unsigned>(p.row),
                static_cast<unsigned>(p.shooterSlot), static_cast<unsigned>(p.shotSeq), static_cast<unsigned>(p.targetEid));
    }
    return nullptr;
}

}  // namespace coop::shots::effect
