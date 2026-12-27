// coop/dev/self_end_drill_watch.cpp -- see coop/dev/self_end_drill.h: the script watches on each class's ending
// function, what a run of one made, and the leg's things as this peer sees them. A thing of the leg is a live actor of
// its class that was not alive when the leg's view began, a hand's actor left out. The watches only observe: every
// call runs. A call that self_end cancelled has no post, so a tally counts only the bodies that ran.

#include "self_end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/player/hand_item.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <vector>

namespace coop::dev::self_end_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace ES = coop::explosion_sync;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowFlare, "self_end_drill", L"prop_flareGren_C",
           L"BndEvt__prop_flareGren_StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowComet, "self_end_drill", L"prop_comet_C",
           L"BndEvt__prop_comet_StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowLithium, "self_end_drill", L"prop_lithium_C", L"ExecuteUbergraph_prop_lithium", Declared);
UE_FACT_FN(kRowMineEnd, "self_end_drill", L"prop_landmine_C",
           L"BndEvt__prop_landmine_Cylinder_K2Node_ComponentBoundEvent_1_ComponentEndOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowTick, "self_end_drill", L"prop_impostor_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowBlast, "self_end_drill", L"explosion_C", L"ReceiveBeginPlay", Declared);

enum Fn : int { kHitFlare, kHitComet, kLithium, kMineEnd, kImpostorTick, kFnCount };
constexpr Kind kFnKind[kFnCount] = {Kind::Flare, Kind::Comet, Kind::Lithium, Kind::Mine, Kind::Impostor};
constexpr int kTagBase = 31;  // the tag of a watch is this plus its Fn; the blast watch is past them
constexpr int32_t kLithiumBlastEntry = 70;
constexpr int kLineCap = 40;

// What a body's pre read, kept to its post.
struct Pending {
    const void* frame = nullptr;  // the call's parameter frame, which names this call until its post
    void*    object = nullptr;
    uint32_t before = 0;
    bool     thing = false, whole = true, byOurCode = false, judged = false;
};

bool g_open = false, g_seen = false;
Kind g_kind = Kind::Flare;
std::vector<ue_wrap::CachedObjRef> g_base;  // the actors that are not the leg's things
uint32_t g_eid = 0, g_total = 0, g_ownBlasts = 0;
int      g_lines = 0;
Tally    g_tally;
Pending  g_pending[kFnCount];
bool     g_allOn = false;  // every ending watch and the blast watch registered

// A host with no ready guest has no capture, so the drill counts the blasts' begin plays itself there.
uint32_t Blasts() { return ModeNow() == Mode::Alone ? g_ownBlasts : ES::GetCounters().captured; }

bool InBase(void* actor) {
    for (const ue_wrap::CachedObjRef& ref : g_base)
        if (ref.Is(actor)) return true;
    return false;
}

void Leave(void* actor) {
    g_base.emplace_back();
    g_base.back().Set(actor);
}

bool BeingDestroyed(void* actor) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"IsActorBeingDestroyed");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(actor, f) && f.Get<bool>(L"ReturnValue");
}

void Note(void* actor) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    if (eid != EL::kInvalidId) g_eid = static_cast<uint32_t>(eid);
    g_seen = true;
}

sg::Verdict OnPre(const sg::Call& c) {
    const int n = c.tag - kTagBase;
    void* const actor = c.object;
    if (n < 0 || n >= kFnCount || !actor) return sg::Verdict::Run;
    if (n == kLithium) {
        static sg::EntryReader s_entry;
        if (s_entry.Of(c) != kLithiumBlastEntry) {
            // A call at the same frame means a cancelled blast call is over: its post must not be read from it.
            if (g_pending[n].frame == c.locals) g_pending[n] = Pending{};
            return sg::Verdict::Run;
        }
    }
    Pending& p = g_pending[n];
    p = Pending{};
    p.frame = c.locals;
    p.object = actor;
    p.before = Blasts();
    p.byOurCode = c.fromOurCode;
    p.thing = g_open && kFnKind[n] == g_kind && !InBase(actor) &&
              !coop::hand_item::IsHandAxisActor(actor);
    if (n == kMineEnd) p.whole = !BeingDestroyed(actor);  // a destroy ends an overlap too: that is no step off
    if (n == kImpostorTick) ReadFlag(actor, L"passTick", p.judged);  // the first tick only arms
    if (p.thing) Note(actor);
    if (p.thing && n == kImpostorTick) ++g_tally.tickCalls;
    return sg::Verdict::Run;
}

void OnPost(const sg::Call& c) {
    const int n = c.tag - kTagBase;
    if (n < 0 || n >= kFnCount || !c.object) return;
    if (g_pending[n].object != c.object || g_pending[n].frame != c.locals) return;  // another call's post
    const Pending p = g_pending[n];
    g_pending[n] = Pending{};
    const uint32_t made = Blasts() - p.before;
    g_total += made;
    if (!p.thing) return;
    g_tally.captures += static_cast<int>(made);
    // No word runs a mine's or an impostor's ending, and fromOurCode is true inside any call of ours (our move of the
    // guest's puppet starts the mine's overlap), so theirs are always the game's own.
    const bool byWord = p.byOurCode && n != kMineEnd && n != kImpostorTick;
    if (n == kImpostorTick) {
        ++g_tally.tickRuns;
        if (p.judged) ++g_tally.judged, g_tally.own = true;
    } else if (p.whole) {
        ++g_tally.bodies;
        (byWord ? g_tally.byWord : g_tally.own) = true;
    } else {
        return;
    }
    if (g_lines < kLineCap && (n != kImpostorTick || p.judged)) {
        ++g_lines;
        UE_LOGI("[SELF-END] %s %s body ran (%s): blasts %u", Peer(), Def(g_kind).name,
                byWord ? "by the mod" : "by the game", made);
    }
}

sg::Verdict OnBlast(const sg::Call&) {
    ++g_ownBlasts;
    return sg::Verdict::Run;
}

void CollectLive(Kind kind, std::vector<void*>& out) {
    out.clear();
    OI::DrainAll();  // the index trails a birth, and "none is left" decides here
    void* const cls = OI::ClassByName(Def(kind).cls);
    if (!cls) return;
    OI::ForEachInstance(cls, [](void* p, void* obj, int32_t) {
        if (!obj || !R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        static_cast<std::vector<void*>*>(p)->push_back(obj);
    }, &out);
}

}  // namespace

void InstallWatches() {
    const ue_wrap::facts::Function* const rows[kFnCount] = {&kRowFlare, &kRowComet, &kRowLithium, &kRowMineEnd,
                                                            &kRowTick};
    int ok = 0;
    for (int i = 0; i < kFnCount; ++i)
        if (sg::WatchName(*rows[i], kTagBase + i, &OnPre, &OnPost)) ++ok;
    const bool blast = sg::WatchName(kRowBlast, kTagBase + kFnCount, &OnBlast, nullptr);
    g_allOn = ok == kFnCount && blast;
    UE_LOGI("[SELF-END] watches: %d of %d ending functions on, the blast watch %s", ok, static_cast<int>(kFnCount),
            blast ? "on" : "REFUSED");
}

bool EndingWatchesOn() { return g_allOn; }

void BeginView(Kind kind) {
    g_kind = kind;
    std::vector<void*> now;
    CollectLive(kind, now);
    g_base.clear();
    for (void* a : now) Leave(a);
    g_open = true;
    g_seen = false;
    g_eid = 0;
    g_lines = 0;
    g_tally = Tally{};
}

void CloseView() { g_open = false; }

void Exclude(void* actor) {
    if (actor) Leave(actor);
}

ViewState ReadView() {
    ViewState v;
    if (!g_open) return v;
    std::vector<void*> now;
    CollectLive(g_kind, now);
    for (void* a : now) {
        if (InBase(a)) continue;
        if (coop::hand_item::IsHandAxisActor(a)) {
            Leave(a);
            continue;
        }
        Note(a);
        if (!v.actor) v.actor = a;
    }
    v.seen = g_seen;
    v.ended = g_seen && !v.actor;
    v.eid = g_eid;
    return v;
}

const Tally& TallyNow() { return g_tally; }

uint32_t TotalCaptures() { return g_total; }

void DestroyView() {
    if (!g_open) return;
    std::vector<void*> now;
    CollectLive(g_kind, now);
    for (void* a : now) {
        if (InBase(a) || coop::hand_item::IsHandAxisActor(a)) continue;
        UE_LOGI("[SELF-END] %s destroys a thing the leg left (%s)", Peer(), Def(g_kind).name);
        E::DestroyActor(a);
    }
}

void ResetWatch() {
    g_open = g_seen = false;
    g_base.clear();
    g_eid = g_total = 0;
    g_tally = Tally{};
    for (Pending& p : g_pending) p = Pending{};
}

}  // namespace coop::dev::self_end_drill::detail
