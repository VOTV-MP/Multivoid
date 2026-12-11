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
#include "ue_wrap/engine/emitter_attach.h"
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

// The windows the bodies of effect rows' items open, a small stack: one body can run inside another (an item used from a
// Blueprint that is itself an item's body). Past the depth a body opens none and is counted. heldWhy is null for a body whose shot
// was reported to the host, else the reason no report could go: its effect is refused all the same and counted as held. A host
// window (the host's own item) refuses nothing: it records the actor the item's own add of the row's component was made on.
struct Window {
    const Row*  row = nullptr;
    void*       bodyFn = nullptr;
    const char* heldWhy = nullptr;
    bool        host = false;
    bool        added = false;    // host: the body's add of the row's component ran
    uint32_t    targetEid = 0;    // host: the element id of the actor it was made on, 0 when it has none
};
constexpr int kMaxDepth = 4;
Window        g_wins[kMaxDepth];
int           g_depth = 0;

uint32_t g_refusedSaid = 0, g_appliedSaid = 0, g_unresolvedSaid = 0, g_classSaid = 0, g_unheldSaid = 0, g_overflowSaid = 0;
bool     g_unknownSaid[kRowCount] = {}, g_cancelSaid[kRowCount] = {};

// The class each row's item is, found lazily and kept: a pointer compare against a frame's class and its parents. A kept class
// that is no longer live is found again; the table is cleared with the world (OnDisconnect).
void* g_rowClass[kRowCount] = {};

void* RowClass(const Row& row) {
    void*& c = g_rowClass[RowIndex(row)];
    if (c && !R::IsLive(c)) c = nullptr;
    if (!c) c = R::FindClass(row.heldClass);
    return c;
}

LaneCounters& Counters() { return detail::MutCounters(); }

SG::Verdict OnAddPre(void* context, void* source, const uint8_t* parms);

// The native pre hook is armed while any open window is an AddComponent row's.
void Rearm() {
    if (!g_preLive) return;
    bool any = false;
    for (int i = 0; i < g_depth; ++i) any = any || g_wins[i].row->effect->kind == EffectKind::AddComponent;
    UH::SetArmed(g_addFn, &OnAddPre, any);
}

void NoteRefused(const Window& w, const char* what) {
    LaneCounters& lane = Counters();
    if (w.heldWhy) {
        ++lane.effectHeld;
    } else {
        ++lane.effectRefused;
        if (w.row->id < kRowIdSpace) ++lane.effectRefusedBy[w.row->id];
    }
    if (g_refusedSaid >= kSaidCap) return;
    ++g_refusedSaid;
    if (w.heldWhy)
        UE_LOGI("shots: effect held row=%u (%s) with no report to the host: %s", static_cast<unsigned>(w.row->id), what, w.heldWhy);
    else
        UE_LOGI("shots: effect refused row=%u (%s)", static_cast<unsigned>(w.row->id), what);
}

// The native pre hook on Actor.AddComponent, armed only while an AddComponent row's body runs (Open). It refuses what the call
// MEANS: an add made from a frame of the row's item whose template is the row's component class. Any other add runs.
SG::Verdict OnAddPre(void* context, void* /*source*/, const uint8_t* parms) {
    if (!g_depth) return SG::Verdict::Run;
    const UH::CallerFrame frame = UH::CurrentCallerFrame();
    void* const owner = frame.function ? R::OuterOf(frame.function) : nullptr;
    if (!owner) return SG::Verdict::Run;
    // A client's window refuses; a host's only records. Where both are open for the one item (a probe's refusal beside the
    // mechanism's own host window), the refusing one answers.
    Window* w     = nullptr;
    Window* hostW = nullptr;
    for (int i = g_depth - 1; i >= 0 && !w; --i) {
        const Row& row = *g_wins[i].row;
        if (row.effect->kind != EffectKind::AddComponent) continue;
        void* cls = RowClass(row);
        if (!cls) {
            // The window is open and the item's class does not resolve: whether this add is the item's cannot be told.
            ++Counters().effectClassUnresolved;
            if (g_classSaid < kSaidCap) {
                ++g_classSaid;
                UE_LOGW("shots: the class %ls of row %u does not resolve: an add from its body is not told from another's", row.heldClass,
                        static_cast<unsigned>(row.id));
            }
            continue;
        }
        if (!R::IsDescendantOfAny(owner, &cls, 1)) continue;
        if (g_wins[i].host) {
            if (!hostW) hostW = &g_wins[i];
        } else {
            w = &g_wins[i];
        }
    }
    if (!w) w = hostW;
    if (!w) return SG::Verdict::Run;
    const Row&        row = *w->row;
    const EffectSpec& e   = *row.effect;
    R::FName want{};
    void*    templateContext = nullptr;
    std::memcpy(&want, parms + g_offTemplateName, sizeof(want));
    std::memcpy(&templateContext, parms + g_offTemplateContext, sizeof(templateContext));
    void* const tmpl = CT::Find(templateContext && R::IsLive(templateContext) ? templateContext : context, want);
    if (!tmpl) {
        ++Counters().effectUnresolved;
        if (g_unresolvedSaid < kSaidCap) {
            ++g_unresolvedSaid;
            UE_LOGW("shots: the template '%ls' of an add from a body of row %u did not resolve", R::ToString(want).c_str(),
                    static_cast<unsigned>(row.id));
        }
        return SG::Verdict::Run;
    }
    if (R::ClassNameOf(tmpl) != e.componentClass) return SG::Verdict::Run;
    if (w->host) {
        // The host's own add runs. The actor it is made on is told to the watchers at the body's end (CloseHost).
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(context);
        w->added     = true;
        w->targetEid = eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
        return SG::Verdict::Run;
    }
    if (RefuseOff()) {
        ++Counters().effectRefuseRan;
        return SG::Verdict::Run;
    }
    NoteRefused(*w, "its add of the item's own component");
    return SG::Verdict::Cancel;
}

// The cookinator's `fired` while its left use runs: the cook is the host's.
SG::Verdict OnFiredPre(const SG::Call&) {
    const Window* w = nullptr;
    for (int i = g_depth - 1; i >= 0 && !w; --i)
        if (g_wins[i].row->effect->kind == EffectKind::Cook) w = &g_wins[i];
    if (!w) return SG::Verdict::Run;
    if (RefuseOff()) {
        ++Counters().effectRefuseRan;
        return SG::Verdict::Run;
    }
    NoteRefused(*w, "its cook");
    return SG::Verdict::Cancel;
}

// ---- the host's effect ----

// The hit actor's root component's collision object type (ECollisionChannel as a byte), or -1 when it does not read.
int RootCollisionType(void* actor) {
    void* const root = E::RootComponentOf(actor);
    ue_wrap::ParamFrame f(root ? R::FindDispatchFunctionCached(R::ClassOf(root), L"GetCollisionObjectType") : nullptr);
    return f.valid() && ue_wrap::Call(root, f) ? static_cast<int>(f.Get<uint8_t>(L"ReturnValue")) : -1;
}

// What the row's gate says of the hit actor, struck at `component`: what the Blueprint's own nodes ask of it after its trace. Unknown
// is the engine unable to say whether the actor already holds the component (a dead actor, an unloaded class, a lookup that did not
// run): its own answer, never a gate's refusal.
enum class GateResult : uint8_t { Pass, Fail, Unknown };

// Which test refused a hit, for a line: its name, and the root's collision object type as read (-1 unread, -2 not asked).
struct GateRead {
    const char* test = "none";
    int         rootType = -2;
};

GateResult Gate(const EffectSpec& e, void* actor, void* component, GateRead* read = nullptr) {
    GateRead  local;
    GateRead& r = read ? *read : local;
    if (e.needsSimulating && !E::IsComponentSimulatingPhysics(component)) {
        r.test = "the hit component does not simulate physics";
        return GateResult::Fail;
    }
    if (e.rootTypes) {
        const int type = RootCollisionType(actor);
        r.rootType = type;
        if (type < 0 || type > 15 || !((e.rootTypes >> type) & 1u)) {
            r.test = "the hit actor's root collision object type is not one the row takes";
            return GateResult::Fail;
        }
    }
    if (e.hitClass && !coop::hand_item::ClassNameIsA(R::ClassNameOf(actor), e.hitClass)) {
        r.test = "the hit actor is not of the row's hit class";
        return GateResult::Fail;
    }
    // An add that makes a component the actor already holds is the Blueprint's own early return.
    if (e.kind == EffectKind::AddComponent) {
        const CT::Presence has = CT::Has(actor, e.componentClass);
        if (has == CT::Presence::Unknown) return GateResult::Unknown;
        if (has == CT::Presence::Present) {
            r.test = "the hit actor already holds the component";
            return GateResult::Fail;
        }
    }
    return GateResult::Pass;
}

// A shot that made no effect, said for the first kSaidCap per session and counted always (the caller's counter): what the trace
// struck (class, component class, distance from the origin), the report's origin and aim, and which test refused it.
uint32_t g_missSaid = 0;

void NoteMiss(const Row& row, const char* outcome, const ue_wrap::trace::Hit& hit, const float origin[3], const float dir[3],
              const GateRead* read) {
    if (g_missSaid >= kSaidCap) return;
    ++g_missSaid;
    const float dx = hit.point.X - origin[0], dy = hit.point.Y - origin[1], dz = hit.point.Z - origin[2];
    UE_LOGI("shots: row %u effect %s: actor=%ls component=%ls dist=%.0f origin=(%.0f,%.0f,%.0f) dir=(%.2f,%.2f,%.2f) test=%s root_type=%d",
            static_cast<unsigned>(row.id), outcome, hit.actor ? R::ClassNameOf(hit.actor).c_str() : L"-",
            hit.component ? R::ClassNameOf(hit.component).c_str() : L"-", std::sqrt(dx * dx + dy * dy + dz * dz), origin[0], origin[1],
            origin[2], dir[0], dir[1], dir[2], read ? read->test : "the trace struck nothing", read ? read->rootType : -2);
}

// One hit whose gate the engine could not answer: counted, and said once for the row with why.
void NoteUnknown(const Row& row) {
    ++Counters().effectUnknown;
    bool& said = g_unknownSaid[RowIndex(row)];
    if (said) return;
    said = true;
    UE_LOGW("shots: row %u: whether the hit actor holds %ls could not be told (the actor was dead, the class not loaded or the "
            "lookup did not run)",
            static_cast<unsigned>(row.id), row.effect->componentClass ? row.effect->componentClass : L"?");
}

// ---- the look, where the component is not made ----

// A look in its span: the particle system component the emitter made, deactivated when its span ends (the component's own
// Blueprint deactivates its emitter at its end).
struct Look {
    ue_wrap::CachedObjRef emitter;
    ue_wrap::CachedObjRef target;   // the actor the emitter is attached to
    const Row*            row = nullptr;
    uint64_t              endMs = 0;
};
constexpr size_t kMaxLooks = 16;
Look             g_looks[kMaxLooks];
uint32_t         g_lookSaid = 0, g_lookDropSaid = 0;

// The emitter template of each look row, loaded once when the hooks settle (Install) and kept by identity: a look does not load an
// asset. One that was freed since is loaded again.
ue_wrap::CachedObjRef g_lookTemplate[kRowCount];

void* LookTemplate(const Row& row) {
    ue_wrap::CachedObjRef& slot = g_lookTemplate[RowIndex(row)];
    void* tmpl = slot.Get();
    if (!tmpl && row.effect && row.effect->lookEmitter) {
        tmpl = ue_wrap::asset_load::LoadObjectByPath(row.effect->lookEmitter);
        if (tmpl) slot.Set(tmpl);
    }
    return tmpl;
}

void DeactivateLooks(bool all) {
    const uint64_t now = coop::net::NowMs();
    for (Look& l : g_looks) {
        if (!l.emitter.Raw()) continue;
        if (!all && now < l.endMs) continue;
        if (void* const em = l.emitter.Get()) ue_wrap::emitter::Deactivate(em);
        l.emitter.Reset();
        l.target.Reset();
        l.row = nullptr;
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
    // The Blueprint writes the field through SetVectorPropertyByName with the aim, then finishes. The finish runs either way: a
    // deferred component left unfinished would stand inert on the target. A failed write leaves the component made: it is counted
    // on its own (effectForceFailed) and the effect still counts as made.
    if (e.writesForce && !CT::SetVectorProperty(comp, L"force", FVector{dir[0], dir[1], dir[2]})) {
        static bool s_said = false;
        ++Counters().effectForceFailed;
        if (!s_said) {
            s_said = true;
            UE_LOGW("shots: the %ls's `force` could not be written; the component is made and finished without it", e.componentClass);
        }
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

bool CanRefuse(const Row& row) {
    if (!row.effect) return false;
    return row.effect->kind == EffectKind::AddComponent ? g_preLive : g_cookLive;
}

void NoteCancelled(const Row& row) {
    ++Counters().effectUnheld;
    bool& said = g_cancelSaid[RowIndex(row)];
    if (said) return;
    said = true;
    UE_LOGE("shots: row %u's use is cancelled on this client: the hook that refuses its effect is not live, and a client never runs a "
            "world-changing effect itself",
            static_cast<unsigned>(row.id));
}

const char* HeldWhy(bool hostCanJudge, bool viewRead) {
    if (!hostCanJudge) return "the host cannot judge yet (world not settled, join cover up, or ready off)";
    if (!viewRead) return "no peer was ready or the aim could not be read";
    return "not every effect hook is live, so no report was sent; this row's own hook refuses its effect";
}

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
                for (const Row& r : kRows)
                    if (r.effect && r.effect->lookEmitter) LookTemplate(r);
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

namespace {

void RemoveAt(int i) {
    for (int j = i; j + 1 < g_depth; ++j) g_wins[j] = g_wins[j + 1];
    g_wins[--g_depth] = Window{};
    Rearm();
}

// The one place a window is pushed, for either role.
void Push(const Row& row, void* bodyFunction, const char* heldWhy, bool host) {
    if (!row.effect) return;
    LaneCounters& lane = Counters();
    // A client's use whose refusing hook is not live never gets here: the fire body cancels it (CanRefuse, NoteCancelled). A host
    // window or a probe's opened without the hook is said, since nothing records or refuses in it.
    const bool live = CanRefuse(row);
    if (!live) {
        if (g_unheldSaid < kSaidCap) {
            ++g_unheldSaid;
            UE_LOGW("shots: row %u's window is not opened: its hook is not live", static_cast<unsigned>(row.id));
        }
        return;
    }
    if (g_depth >= kMaxDepth) {
        ++lane.effectWindowOverflow;
        if (g_overflowSaid < kSaidCap) {
            ++g_overflowSaid;
            UE_LOGW("shots: row %u's body is nested past %d windows: its effect is not held here", static_cast<unsigned>(row.id),
                    kMaxDepth);
        }
        return;
    }
    g_wins[g_depth] = Window{};
    g_wins[g_depth].row     = &row;
    g_wins[g_depth].bodyFn  = bodyFunction;
    g_wins[g_depth].heldWhy = heldWhy;
    g_wins[g_depth].host    = host;
    ++g_depth;
    Rearm();
}

}  // namespace

void Open(const Row& row, void* bodyFunction, const char* heldWhy) { Push(row, bodyFunction, heldWhy, /*host=*/false); }

// The host's own item fires natively; its add of a look row's component is recorded so the look reaches every copy. A row with no
// look has nothing to tell.
void OpenHost(const Row& row, void* bodyFunction) {
    if (!row.effect || row.effect->kind != EffectKind::AddComponent || !row.effect->lookEmitter) return;
    Push(row, bodyFunction, nullptr, /*host=*/true);
}

void Close(void* bodyFunction) {
    for (int i = g_depth - 1; i >= 0; --i) {
        if (g_wins[i].bodyFn != bodyFunction) continue;
        RemoveAt(i);
        return;
    }
}

// MTA relays a bullet by its source, whoever the source is (CGame.cpp:2577, RelayNearbyPacket): the host's own shot is told to the
// near watchers as a client's is, and the effect's look with it.
void CloseHost(void* bodyFunction, uint8_t slot, uint16_t seq, const float origin[3]) {
    for (int i = g_depth - 1; i >= 0; --i) {
        if (g_wins[i].bodyFn != bodyFunction || !g_wins[i].host) continue;
        const Window w = g_wins[i];
        RemoveAt(i);
        if (!w.added) return;
        if (!w.targetEid || !origin) {
            ++Counters().effectLookNoTarget;
            return;
        }
        coop::shots::cue::SendEffect(slot, *w.row, seq, w.targetEid, origin);
        return;
    }
}

// A body that ended without its post (an aborted one) leaves its window open: it is closed here, so a refusal is never armed
// outside a body of the item.
void Tick() {
    DeactivateLooks(/*all=*/false);
    for (int i = g_depth - 1; i >= 0; --i) {
        if (g_wins[i].bodyFn && SG::IsBodyActive(g_wins[i].bodyFn)) continue;
        ++Counters().effectScopeLeaked;
        Close(g_wins[i].bodyFn);
    }
}

// A world's change and a session's end both land here: the windows close, the looks end, and what was found of the world (the
// items' classes) is forgotten.
void OnDisconnect() {
    for (Window& w : g_wins) w = Window{};
    g_depth = 0;
    Rearm();
    DeactivateLooks(/*all=*/true);
    for (void*& c : g_rowClass) c = nullptr;
    for (bool& s : g_unknownSaid) s = false;
    for (bool& s : g_cancelSaid) s = false;
    g_refusedSaid = g_appliedSaid = g_missSaid = g_lookSaid = g_lookDropSaid = g_unresolvedSaid = g_classSaid = g_unheldSaid = g_overflowSaid = 0;
}

const char* Make(uint8_t slot, uint16_t seq, void* puppet, const Row& row, const float origin[3], const float dir[3], bool& made) {
    made = false;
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
        NoteMiss(row, "hit nothing", hit, origin, unit, nullptr);
        return nullptr;
    }
    GateRead          read;
    const GateResult gate = Gate(e, hit.actor, hit.component, &read);
    if (gate == GateResult::Fail) {
        ++lane.effectGated;
        NoteMiss(row, "gated", hit, origin, unit, &read);
        return nullptr;
    }
    if (gate == GateResult::Unknown) {
        NoteUnknown(row);
        return nullptr;
    }
    const char* why = e.kind == EffectKind::Cook ? CookEffect(hit.actor) : AddComponentEffect(e, hit.actor, unit);
    if (why) return why;
    made = true;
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
    // A look the receiver's own tests drop is its own counted outcome (the target's birth may not be here yet; the state arrives by
    // its own lanes), never a refusal of the message.
    const auto dropped = [&](const char* why) -> const char* {
        ++lane.effectLookDropped;
        lane.effectLookDropWhy = why;
        if (g_lookDropSaid < kSaidCap) {
            ++g_lookDropSaid;
            UE_LOGI("shots: effect look dropped row=%u target=%u: %s", static_cast<unsigned>(p.row), static_cast<unsigned>(p.targetEid), why);
        }
        return nullptr;
    };
    void* const actor = coop::element::LivePropActor(static_cast<coop::element::ElementId>(p.targetEid));
    if (!actor) return dropped("ShotEffect target is not here");
    // The copy's own test, not the host's gate (the host judged and applied): the element is a live prop, it is of a class the row's
    // effect applies to (none named: any prop, which the host's gate admitted), and no look of this row is attached to it yet.
    if (row->effect->hitClass && !coop::hand_item::ClassNameIsA(R::ClassNameOf(actor), row->effect->hitClass))
        return dropped("ShotEffect target is not of a class the row applies to");
    for (const Look& l : g_looks)
        if (l.row == row && l.emitter.Get() && l.target.Get() == actor) return dropped("ShotEffect target already carries this look");
    Look* place = nullptr;
    for (Look& l : g_looks)
        if (!l.emitter.Get()) {
            place = &l;
            break;
        }
    if (!place) return dropped("ShotEffect looks at their cap");
    void* const emitter = ue_wrap::emitter::SpawnAttachedAtBoundsCentre(actor, LookTemplate(*row));
    if (!emitter) return dropped("ShotEffect look did not spawn");
    place->emitter.Set(emitter);
    place->target.Set(actor);
    place->row = row;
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
