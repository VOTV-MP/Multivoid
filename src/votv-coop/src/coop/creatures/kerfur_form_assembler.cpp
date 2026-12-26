// coop/creatures/kerfur_form_assembler.cpp -- see kerfur_form_assembler.h. Registers the conversion verbs
// (dropKerfurProp, spawnKerfuro, the inline turn-on of kerfur_inline_turn_on) with the script-body gate and,
// with its own post-hooks on FinishSpawningActor and K2_DestroyActor, measures whether a kerfur-form spawn
// or self-destroy lands inside the verb's bracket. The counters accrue whenever the session is active and
// both summary lines are dumped at disconnect, so a run never ends having measured nothing; the per-catch
// verbose lines sit behind the script_gate_log row with a cap, and every line carries the role. Attribution
// is deterministic: a spawn is the successor when its class is a kerfur form (the floppy is told apart by
// class), and a destroy is the verb's own victim when the dying actor is the bracket's context. On top of
// the counters, an in-bracket or in-request-scope successor spawn stores the finished actor in a one-shot
// thread-local slot that kerfur_convert consumes at the paired destroy edge, so it no longer guesses the
// successor by proximity. This module suppresses and converges nothing; the verb bodies run unchanged.

#include "coop/creatures/kerfur_form_assembler.h"

#include "coop/config/config.h"
#include "coop/creatures/kerfur_inline_turn_on.h"  // the boxes whose own actionOptionIndex is the turn-on
#include "coop/element/element.h"    // ElementId, kInvalidId (gate 1 per-eid read)
#include "coop/element/registry.h"   // Registry::EidForActor (gate 1 per-eid read)
#include "coop/net/session.h"
#include "coop/session/net_pump.h"  // TickSerial: the capture's freshness clock

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cwchar>

namespace coop::kerfur_form_assembler {
namespace {

namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace sg = ue_wrap::script_gate;
namespace P  = ue_wrap::profile;
namespace E  = coop::element;

// The watch tags echoed back in the gate's call.
constexpr int kVerbTurnOff = 1;  // dropKerfurProp -- NPC -> prop (destroys the NPC self)
constexpr int kVerbTurnOn  = 2;  // spawnKerfuro   -- prop -> NPC (destroys the prop self)
constexpr int kVerbInlineOn = 3;  // a box's actionOptionIndex at the turn-on action -- prop -> NPC, the same

// The two verbs watched by name here (the inline turn-on's rows are kerfur_inline_turn_on's), and the two
// native seams. The rows' names are the identity the ambient window publishes (gate on the name, never on the
// tag), so the same pointers are what InKerfurVerb compares.
UE_FACT_FN(kRowDropKerfurProp, "kerfur_form_assembler", nullptr, L"dropKerfurProp", AnyClass);
UE_FACT_FN(kRowSpawnKerfuro, "kerfur_form_assembler", nullptr, L"spawnKerfuro", AnyClass);
UE_FACT_FN(kRowFinishSpawningActor, "kerfur_form_assembler", L"GameplayStatics", L"FinishSpawningActor", Declared);
UE_FACT_FN(kRowK2DestroyActor, "kerfur_form_assembler", L"Actor", L"K2_DestroyActor", Declared);

// The inline bracket: the body and the box it opened with. Its name says nothing, many classes'
// actionOptionIndex being watched, so it is known by the two.
thread_local void* tls_inlineFn  = nullptr;
thread_local void* tls_inlineBox = nullptr;

// Is the calling thread inside one of our own verbs? The gates below must not test the
// active flag alone: it is true for any registered verb on this thread, and other modules
// publish verb ids 1 and 2 for their own verbs (the container's addObject, the drive's put-in and
// pulled-out, the broom's stroke), so the id would not help either. Under a foreign verb's
// bracket an unrelated spawn would count as ours and the request-scope test would go false.
// Reachable: the coin gun destroying a kerfur prop nests our destroy inside its bracket.
bool InKerfurVerb(const sg::Active& av) {
    if (!av.active) return false;
    if (tls_inlineFn && av.function == tls_inlineFn && av.object == tls_inlineBox) return true;
    if (!av.name) return false;
    return av.name == kRowDropKerfurProp.Name() || av.name == kRowSpawnKerfuro.Name() ||
           std::wcscmp(av.name, kRowDropKerfurProp.Name()) == 0 ||
           std::wcscmp(av.name, kRowSpawnKerfuro.Name()) == 0;
}

coop::net::Session* g_session = nullptr;

// The form and floppy class pointers, resolved lazily on the game thread for the spawn filter;
// null until resolved, so a spawn never mis-attributes.
std::atomic<void*> g_npcClass{nullptr};     // kerfurOmega_C     (turn-ON successor + turn-OFF victim)
std::atomic<void*> g_propClass{nullptr};    // prop_kerfurOmega_C (turn-OFF successor + turn-ON victim)
std::atomic<void*> g_floppyClass{nullptr};  // prop_floppyDisc_C  (the incidental floppy spawn)
std::atomic<bool>  g_classesResolved{false};

// The two native seams, patched once for the process. Own hooks, idempotent and multi-patch, so
// they coexist with host_spawn_watcher's FinishSpawningActor patch.
std::atomic<bool> g_seamsInstalled{false};

// The containment counters, accruing whenever the session is enabled.
std::atomic<std::uint64_t> g_spawnFormInWindow{0};   // kerfur-form successor spawned INSIDE a bracket
std::atomic<std::uint64_t> g_spawnFormOutWindow{0};  // kerfur-form successor spawned OUTSIDE any bracket
std::atomic<std::uint64_t> g_spawnFloppyInWindow{0}; // the floppy spawned inside a bracket (class-distinguished)
std::atomic<std::uint64_t> g_spawnOtherInWindow{0};  // an in-window spawn that is neither form nor floppy; the filter must reject it
std::atomic<std::uint64_t> g_destroySelfInWindow{0}; // dying actor == bracket Context (the verb's self-destroy)
std::atomic<std::uint64_t> g_destroyOtherInWindow{0};// a kerfur-class actor != Context destroyed inside a bracket (anomaly)
std::atomic<std::uint64_t> g_destroyKerfurOutWindow{0}; // a kerfur-class actor destroyed OUTSIDE any bracket
std::atomic<std::uint64_t> g_catchTurnOff{0};        // dropKerfurProp bodies caught at the gate
std::atomic<std::uint64_t> g_catchTurnOn{0};         // turn-on bodies caught at the gate

// The observe gates, measuring what the repoint-at-birth design rests on. Gate 1: does the
// verb's context actor carry an eid at entry? The repoint has no source otherwise. Also the
// re-entry tripwire: a same-eid bracket opened while one is open on this thread is the
// double-capture hazard.
std::atomic<std::uint64_t> g_entryEidBound{0};       // A had a live eid at verb entry (repoint has a source)
std::atomic<std::uint64_t> g_entryEidUnbound{0};     // A had NO eid at verb entry (nothing to repoint -- HALT-relevant)
std::atomic<std::uint64_t> g_entrySameEidReentry{0}; // nested bracket on the SAME eid (contested/re-entrant -- HALT)
// Gate 3b, the per-bracket seam order: within one bracket, did the successor's spawn fire
// before the self-destroy? The repoint migrates identity at the successor's birth, so a
// self-destroy with no preceding in-bracket spawn would strand the eid on the dying actor.
std::atomic<std::uint64_t> g_orderSpawnBeforeDestroy{0}; // GOOD: form-spawn preceded self-destroy in-bracket
std::atomic<std::uint64_t> g_orderDestroyNoSpawn{0};     // VIOLATION: self-destroy, no in-bracket form-spawn (HALT)
// Gate 3c: is the finished successor a real, index-assigned, live object at
// FinishSpawningActor? The repoint target must be valid there.
std::atomic<std::uint64_t> g_spawnBIndexLive{0};     // B had a live internal index at spawn (repoint target valid)
std::atomic<std::uint64_t> g_spawnBIndexDead{0};     // B's index not live at spawn (HALT -- repoint would dangle)

// The per-bracket order record, thread-local: the verb runs synchronously on the game thread,
// so one slot tracks the outermost of our verbs, and a verb entered inside another is counted as
// an anomaly. Reset at each outermost verb entry (OwnVerbRunning).
thread_local bool     tls_spawnFormFiredThisBracket = false;
thread_local void*    tls_bracketCtx = nullptr;       // the Context whose bracket owns the TLS record
thread_local E::ElementId tls_bracketEntryEid = E::kInvalidId; // A's eid captured at entry (for re-entry check)

// The deterministic successor, captured in-bracket and consumed once by kerfur_convert at the
// verb's return. Thread-local: the verb and both seams run synchronously on the game thread.
// Cleared at each outermost verb entry, plus a freshness backstop, so a capture never outlives its
// bracket.
// Two seconds of play in session ticks, however long a script body runs before the consumer looks.
constexpr uint64_t kCaptureFreshTicks = 120;
thread_local void*   tls_capturedForm    = nullptr;   // B's actor pointer (nullptr = slot empty)
thread_local int32_t tls_capturedFormIdx = -1;        // B's GUObjectArray internal index (for liveness)
thread_local bool    tls_capturedIsNpc   = false;     // true = kerfurOmega_C (turn-ON B); false = prop (turn-OFF B)
thread_local uint64_t tls_capturedLastTick = 0;      // the last session tick the capture is fresh on

// The verbose per-catch log cap; the counters are uncapped and always on.
constexpr int kLogCap = 128;
std::atomic<int> g_logged{0};

// Latched: the row is read once, not on every check of a hot path.
bool LogVerbose() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::script_gate_log);
    return s;
}
bool IsHostRole() { return g_session && g_session->role() == coop::net::Role::Host; }
const char* RoleTag() { return IsHostRole() ? "HOST" : "CLIENT"; }

// Is `cls` a kerfur form, the NPC or the prop family?
bool IsKerfurFormClass(void* cls) {
    void* bases[2] = {g_npcClass.load(std::memory_order_relaxed),
                      g_propClass.load(std::memory_order_relaxed)};
    if (!bases[0] || !bases[1]) return false;
    return R::IsDescendantOfAny(cls, bases, 2);
}
// The floppy class is looked up where it is used, one index lookup until it is listed, and kept only
// once found: an optional class is never memoised as missing.
bool IsFloppyClass(void* cls) {
    void* fb = g_floppyClass.load(std::memory_order_relaxed);
    if (!fb && GT::IsGameThread()) {
        fb = ue_wrap::object_index::ClassByName(L"prop_floppyDisc_C");
        if (fb) g_floppyClass.store(fb, std::memory_order_relaxed);
    }
    return fb && R::IsDescendantOfAny(cls, &fb, 1);
}
// Is `cls` the NPC form rather than the prop form? Called only after the form test, to tag the
// captured successor's direction.
bool IsKerfurNpcClass(void* cls) {
    void* nb = g_npcClass.load(std::memory_order_relaxed);
    return nb && R::IsDescendantOfAny(cls, &nb, 1);
}
// Record the freshly finished successor in the one-shot slot, only when it has a live index.
// Overwrites any prior slot.
void StoreCapturedForm(void* b, int32_t idx, void* cls) {
    tls_capturedForm    = b;
    tls_capturedFormIdx = idx;
    tls_capturedIsNpc   = IsKerfurNpcClass(cls);
    tls_capturedLastTick = coop::net_pump::TickSerial() + kCaptureFreshTicks;
}
// The verb UFunctions seen at entry. A name watch fires for every class's function of that name,
// so each form's declaration is its own UFunction; the cooked game has one per verb per form class.
constexpr int kMaxVerbFns = 8;
void* g_verbFns[kMaxVerbFns] = {};
int   g_verbFnCount = 0;
bool  g_saidVerbFnsFull = false;

void NoteVerbFn(void* fn) {
    for (int i = 0; i < g_verbFnCount; ++i)
        if (g_verbFns[i] == fn) return;
    if (g_verbFnCount < kMaxVerbFns) { g_verbFns[g_verbFnCount++] = fn; return; }
    if (!g_saidVerbFnsFull) {
        g_saidVerbFnsFull = true;
        UE_LOGW("[kerfur_asm] more than %d conversion-verb functions -- a verb nested in an untracked one "
                "reads as outermost", kMaxVerbFns);
    }
}

// Is one of our verbs already running on this thread? The gate publishes a body's scope only after
// its pre callbacks, so at a verb's entry this sees the verbs around it and never the verb itself.
// The gate's depth cannot answer this: it counts every watched body, any consumer's, and the prop's
// actionOptionIndex -- which other lanes name-watch -- calls spawnKerfuro from its event graph, so a
// press's verb sits at depth 2 while being the outermost of ours.
bool OwnVerbRunning() {
    for (int i = 0; i < g_verbFnCount; ++i)
        if (sg::IsBodyActive(g_verbFns[i])) return true;
    return false;
}

// The gate's pre callback, observe-only: every verb runs.
sg::Verdict OnVerbEntry(const sg::Call& b) {
    if (b.tag == kVerbInlineOn &&
        coop::kerfur_inline_turn_on::Read(b).kind != coop::kerfur_inline_turn_on::Kind::TurnOn)
        return sg::Verdict::Run;  // the body's other actions open no bracket
    if (b.tag == kVerbTurnOff) g_catchTurnOff.fetch_add(1, std::memory_order_relaxed);
    else                       g_catchTurnOn.fetch_add(1, std::memory_order_relaxed);

    // Gate 1: the context's eid at entry, a registry map read, not an engine call.
    const E::ElementId entryEid = E::Registry::Get().EidForActor(b.object);
    const bool bound = (entryEid != E::kInvalidId);
    if (bound) g_entryEidBound.fetch_add(1, std::memory_order_relaxed);
    else       g_entryEidUnbound.fetch_add(1, std::memory_order_relaxed);

    // Gate 3b: the per-bracket order record resets on the outermost entry. A nested bracket on the
    // same eid is the double-capture hazard: counted, and the outer record is kept.
    const bool outermost = !OwnVerbRunning();
    NoteVerbFn(b.function);
    if (outermost) {
        tls_spawnFormFiredThisBracket = false;
        tls_bracketCtx = b.object;
        tls_bracketEntryEid = entryEid;
        tls_capturedForm = nullptr;      // a fresh capture slot per outermost verb
        tls_capturedFormIdx = -1;
        tls_inlineFn = nullptr;
        tls_inlineBox = nullptr;
    } else if (bound && entryEid == tls_bracketEntryEid) {
        g_entrySameEidReentry.fetch_add(1, std::memory_order_relaxed);
    }
    if (b.tag == kVerbInlineOn) {
        tls_inlineFn = b.function;
        tls_inlineBox = b.object;
    }

    if (!LogVerbose()) return sg::Verdict::Run;
    if (g_logged.fetch_add(1, std::memory_order_relaxed) >= kLogCap) return sg::Verdict::Run;
    const wchar_t* verb = (b.tag == kVerbTurnOff)  ? kRowDropKerfurProp.Name()
                          : (b.tag == kVerbTurnOn) ? kRowSpawnKerfuro.Name()
                                                   : L"actionOptionIndex";
    std::wstring cls = R::ClassNameOf(b.object);
    UE_LOGI("[kerfur_asm][%s] VERB %ls tag=%d Context=%p class=%ls depth=%d outermost=%d eid=%s%u (observe-only)",
            RoleTag(), verb, b.tag, b.object, cls.c_str(), b.depth, outermost ? 1 : 0,
            bound ? "" : "UNBOUND:", bound ? entryEid : 0u);
    return sg::Verdict::Run;
}

// The inline body is over: its bracket goes with it, or a box that stood through it would still read as in a verb
// at its next other action.
void OnInlineEnd(const sg::Call& b) {
    if (b.function != tls_inlineFn || b.object != tls_inlineBox) return;
    tls_inlineFn = nullptr;
    tls_inlineBox = nullptr;
}

// The spawn seam, a FinishSpawningActor post-hook; the result is the finished actor.
void OnFinishSpawn(void* /*context*/, void* /*sourceObject*/, void* spawnedResult) {
    if (!sg::IsEnabled() || !spawnedResult) return;  // no cost in solo SP
    void* cls = R::ClassOf(spawnedResult);
    if (!cls) return;
    const bool isForm   = IsKerfurFormClass(cls);
    const bool isFloppy = !isForm && IsFloppyClass(cls);
    if (!isForm && !isFloppy) {
        // Gate 2's reject side: an in-window spawn that is neither a form successor nor the floppy
        // (loot, an explosion, anything the conversion graph spawns inside the bracket) must be
        // rejected as a repoint target. Counting it proves the filter rejects a non-successor, a
        // different claim from catching every true successor. Out of window, neither is an ordinary
        // world spawn and is ignored.
        const sg::Active av = sg::CurrentThreadCall();
        if (InKerfurVerb(av)) {
            g_spawnOtherInWindow.fetch_add(1, std::memory_order_relaxed);
            if (LogVerbose() && g_logged.fetch_add(1, std::memory_order_relaxed) < kLogCap) {
                std::wstring cn = R::ClassNameOf(spawnedResult);
                UE_LOGI("[kerfur_asm][%s] SPAWN OTHER IN-WINDOW actor=%p class=%ls verb=%ls depth=%d "
                        "-- filter REJECTS (not form, not floppy; NOT a repoint target)",
                        RoleTag(), spawnedResult, cn.c_str(), av.name ? av.name : L"<none>", av.depth);
            }
        }
        return;
    }

    // The host executing a client's request runs the verb through our own reflected call, which
    // the gate brackets like the local toggle, so one window serves both routes.
    const sg::Active av = sg::CurrentThreadCall();
    const bool inVerb  = InKerfurVerb(av);
    bool bIndexLive = false;
    int32_t bIdx = -1;
    if (isForm) {
        if (inVerb) {
            g_spawnFormInWindow.fetch_add(1, std::memory_order_relaxed);
            // Gate 3b: the form spawn fired in this bracket, so the later self-destroy can prove
            // the order.
            tls_spawnFormFiredThisBracket = true;
            // Gate 3c: a live index at FinishSpawningActor?
            bIdx = R::InternalIndexOf(spawnedResult);
            bIndexLive = R::IsLiveByIndex(spawnedResult, bIdx);
            if (bIndexLive) { g_spawnBIndexLive.fetch_add(1, std::memory_order_relaxed);
                              StoreCapturedForm(spawnedResult, bIdx, cls); }  // captured inside the verb
            else            g_spawnBIndexDead.fetch_add(1, std::memory_order_relaxed);
        } else {
            g_spawnFormOutWindow.fetch_add(1, std::memory_order_relaxed);
        }
    } else {  // floppy
        if (inVerb) g_spawnFloppyInWindow.fetch_add(1, std::memory_order_relaxed);
    }
    if (LogVerbose() && g_logged.fetch_add(1, std::memory_order_relaxed) < kLogCap) {
        std::wstring cn = R::ClassNameOf(spawnedResult);
        const char* scope = inVerb ? "IN-WINDOW" : "out-of-window";
        UE_LOGI("[kerfur_asm][%s] SPAWN %ls actor=%p class=%ls %s verb=%ls depth=%d bIdx=%d bLive=%d",
                RoleTag(), isForm ? L"FORM" : L"floppy", spawnedResult, cn.c_str(),
                scope, av.name ? av.name : L"<none>", av.depth, bIdx, bIndexLive ? 1 : 0);
    }
}

// The destroy seam, a K2_DestroyActor post-hook; the context is the dying actor.
void OnDestroy(void* context, void* /*sourceObject*/, void* /*result*/) {
    if (!sg::IsEnabled() || !context) return;  // no cost in solo SP
    void* cls = R::ClassOf(context);
    if (!cls || !IsKerfurFormClass(cls)) return;  // only kerfur-class destroys interest us

    const sg::Active av = sg::CurrentThreadCall();
    const char* kind;
    bool orderGood = false;
    if (!InKerfurVerb(av)) {
        g_destroyKerfurOutWindow.fetch_add(1, std::memory_order_relaxed);
        kind = "out-of-window";
    } else if (context == av.object) {  // IDENTITY invariant: the verb's own self-destroy
        g_destroySelfInWindow.fetch_add(1, std::memory_order_relaxed);
        // Gate 3b: did the form spawn already fire in this bracket? A self-destroy with none
        // strands the eid.
        if (tls_spawnFormFiredThisBracket && context == tls_bracketCtx) {
            g_orderSpawnBeforeDestroy.fetch_add(1, std::memory_order_relaxed);
            orderGood = true;
            kind = "IN-WINDOW self (order OK: spawn<destroy)";
        } else {
            g_orderDestroyNoSpawn.fetch_add(1, std::memory_order_relaxed);
            kind = "IN-WINDOW self (ORDER VIOLATION: destroy w/o in-bracket spawn)";
        }
    } else {
        g_destroyOtherInWindow.fetch_add(1, std::memory_order_relaxed);
        kind = "IN-WINDOW non-self(anomaly)";
    }
    (void)orderGood;
    if (LogVerbose() && g_logged.fetch_add(1, std::memory_order_relaxed) < kLogCap) {
        std::wstring cn = R::ClassNameOf(context);
        UE_LOGI("[kerfur_asm][%s] DESTROY actor=%p class=%ls %s verb=%ls ctx=%p depth=%d",
                RoleTag(), context, cn.c_str(), kind, av.name ? av.name : L"<none>", av.object, av.depth);
    }
}

// Resolve the classes and patch the two seams; game thread only, retried until everything
// binds, latched once installed.
void EnsureSeamsInstalled() {
    if (g_seamsInstalled.load(std::memory_order_acquire)) return;
    if (!GT::IsGameThread()) return;

    if (!g_classesResolved.load(std::memory_order_relaxed)) {
        if (!g_npcClass.load(std::memory_order_relaxed))
            g_npcClass.store(R::FindClass(L"kerfurOmega_C"), std::memory_order_relaxed);
        if (!g_propClass.load(std::memory_order_relaxed))
            g_propClass.store(R::FindClass(L"prop_kerfurOmega_C"), std::memory_order_relaxed);
        // The two form bases must resolve before the filters mean anything; the floppy is looked up
        // where it is counted (IsFloppyClass).
        if (!g_npcClass.load(std::memory_order_relaxed) ||
            !g_propClass.load(std::memory_order_relaxed))
            return;  // retry next tick
        g_classesResolved.store(true, std::memory_order_relaxed);
    }

    const ue_wrap::facts::Resolved finishSpawnFn = ue_wrap::facts::Resolve(kRowFinishSpawningActor);
    const ue_wrap::facts::Resolved destroyFn     = ue_wrap::facts::Resolve(kRowK2DestroyActor);
    if (!finishSpawnFn || !destroyFn) return;  // retry next tick

    const bool a = ue_wrap::ufunction_hook::InstallPostHook(finishSpawnFn, &OnFinishSpawn);
    const bool b = ue_wrap::ufunction_hook::InstallPostHook(destroyFn, &OnDestroy);
    g_seamsInstalled.store(true, std::memory_order_release);  // latch regardless (idempotent hooks)
    UE_LOGI("[kerfur_asm] containment seams installed: FinishSpawningActor=%d K2_DestroyActor=%d "
            "(npc=%p prop=%p; the floppy class is looked up where it is counted)", a ? 1 : 0, b ? 1 : 0,
            g_npcClass.load(std::memory_order_relaxed), g_propClass.load(std::memory_order_relaxed));
}

void DumpSummary(const char* when) {
    UE_LOGI("[kerfur_asm][%s] CONTAINMENT SUMMARY (%s): catch{off=%llu on=%llu} "
            "spawn{formIn=%llu formOut=%llu floppyIn=%llu otherIn=%llu} "
            "destroy{selfIn=%llu otherIn=%llu kerfurOut=%llu} -- IN-window good, "
            "OUT/anomaly = a capture the window missed, which halts the lane; "
            "spawn.otherIn = loot/explosion the filter REJECTED (the reject side -- must NOT be formIn)",
            RoleTag(), when,
            (unsigned long long)g_catchTurnOff.load(std::memory_order_relaxed),
            (unsigned long long)g_catchTurnOn.load(std::memory_order_relaxed),
            (unsigned long long)g_spawnFormInWindow.load(std::memory_order_relaxed),
            (unsigned long long)g_spawnFormOutWindow.load(std::memory_order_relaxed),
            (unsigned long long)g_spawnFloppyInWindow.load(std::memory_order_relaxed),
            (unsigned long long)g_spawnOtherInWindow.load(std::memory_order_relaxed),
            (unsigned long long)g_destroySelfInWindow.load(std::memory_order_relaxed),
            (unsigned long long)g_destroyOtherInWindow.load(std::memory_order_relaxed),
            (unsigned long long)g_destroyKerfurOutWindow.load(std::memory_order_relaxed));
    // The observe gates are green only when every halt signal is zero: unbound, same-eid
    // re-entry, destroy without spawn, dead index.
    UE_LOGI("[kerfur_asm][%s] 2a-OBSERVE GATES (%s): g1_entry{bound=%llu UNBOUND=%llu reentrySameEid=%llu} "
            "g3b_order{spawn<destroy=%llu DESTROY_NO_SPAWN=%llu} g3c_Bindex{live=%llu DEAD=%llu} "
            "-- GREEN iff UNBOUND=0 & reentrySameEid=0 & DESTROY_NO_SPAWN=0 & DEAD=0",
            RoleTag(), when,
            (unsigned long long)g_entryEidBound.load(std::memory_order_relaxed),
            (unsigned long long)g_entryEidUnbound.load(std::memory_order_relaxed),
            (unsigned long long)g_entrySameEidReentry.load(std::memory_order_relaxed),
            (unsigned long long)g_orderSpawnBeforeDestroy.load(std::memory_order_relaxed),
            (unsigned long long)g_orderDestroyNoSpawn.load(std::memory_order_relaxed),
            (unsigned long long)g_spawnBIndexLive.load(std::memory_order_relaxed),
            (unsigned long long)g_spawnBIndexDead.load(std::memory_order_relaxed));
    // The gate underneath, which counts what the assembler above cannot see. The off-thread count
    // is the one that must stay zero: a watched body reached off the game thread was passed
    // through, so a capture there never ran. matched counts only watched bodies, so a session
    // in which nobody used a watched verb reads zero there by design.
    const sg::Stats gs = sg::GetStats();
    UE_LOGI("[kerfur_asm][%s] SCRIPT GATE (%s): installed=%d enabled=%d watches{exact=%d name=%d} "
            "bodies{matched=%llu cancelled=%llu off_thread=%llu faults=%llu} "
            "-- GREEN iff off_thread=0 and faults=0",
            RoleTag(), when, gs.installed ? 1 : 0, gs.enabled ? 1 : 0, gs.watches, gs.nameWatches,
            gs.matched, gs.cancelled, gs.offGameThread, gs.faults);
}

}  // namespace

void LogSummary(const char* when) { DumpSummary(when); }

// The capture accessors, consumed by kerfur_convert.
CapturedForm ConsumeCapturedForm(bool wantNpc) {
    CapturedForm out{nullptr, -1};
    if (!tls_capturedForm) return out;                       // slot empty
    // The freshness backstop: the store is one-shot and cleared at each bracket entry, but a
    // conversion that spawned no matching successor and then consumes could otherwise pull a
    // prior bracket's; a capture is valid only within its own verb window.
    if (coop::net_pump::TickSerial() > tls_capturedLastTick) {
        tls_capturedForm = nullptr; tls_capturedFormIdx = -1;
        return out;
    }
    if (tls_capturedIsNpc != wantNpc) return out;            // wrong direction: leave for the right consumer
    if (!R::IsLiveByIndex(tls_capturedForm, tls_capturedFormIdx)) {  // died since capture
        tls_capturedForm = nullptr; tls_capturedFormIdx = -1;
        return out;
    }
    out.actor = tls_capturedForm;
    out.idx   = tls_capturedFormIdx;
    tls_capturedForm = nullptr; tls_capturedFormIdx = -1;    // one-shot
    return out;
}

bool IsCapturedForm(void* actor) {
    // A non-consuming peek: is `actor` the successor in the capture slot? The keyed-express
    // suppressor in prop_lifecycle reads it to decide that this prop is the conversion's
    // successor, whose express KerfurConvert owns, and skips the generic spawn. It must not
    // consume: the converge at the verb's return still needs the slot.
    if (!actor || actor != tls_capturedForm) return false;
    if (coop::net_pump::TickSerial() > tls_capturedLastTick) return false;
    return R::IsLiveByIndex(tls_capturedForm, tls_capturedFormIdx);
}

bool HasCapturedForm(bool wantNpc) {
    // The same tests as the consume, without clearing the slot.
    if (!tls_capturedForm || tls_capturedIsNpc != wantNpc) return false;
    if (coop::net_pump::TickSerial() > tls_capturedLastTick) return false;
    return R::IsLiveByIndex(tls_capturedForm, tls_capturedFormIdx);
}

void Install(coop::net::Session* session) {
    g_session = session;
    // Once per process: subsystems::Install is a retry pump, and each registration takes the gate's
    // lock and scans its table for a duplicate. A name watch lives as long as the process.
    static bool s_tried = false;
    if (s_tried) return;
    s_tried = true;
    const bool off = sg::WatchName(kRowDropKerfurProp, kVerbTurnOff, &OnVerbEntry, nullptr);
    const bool on  = sg::WatchName(kRowSpawnKerfuro,   kVerbTurnOn,  &OnVerbEntry, nullptr);
    const bool inl = coop::kerfur_inline_turn_on::Watch(kVerbInlineOn, &OnVerbEntry, &OnInlineEnd);
    if (off && on && inl) UE_LOGI("kerfur_form_assembler: the conversion verbs are registered");
    else UE_LOGE("kerfur_form_assembler: a conversion verb watch was refused (turn_off=%d turn_on=%d inline=%d)",
                 off ? 1 : 0, on ? 1 : 0, inl ? 1 : 0);
}

void Tick() {
    EnsureSeamsInstalled();    // GT class + Func-seam bind (retries until latched)
}

void OnDisconnect() {
    DumpSummary("session-end");  // ALWAYS -- the measurement is never behind the log gate
    g_logged.store(0, std::memory_order_relaxed);  // fresh verbose budget next session
}

}  // namespace coop::kerfur_form_assembler
