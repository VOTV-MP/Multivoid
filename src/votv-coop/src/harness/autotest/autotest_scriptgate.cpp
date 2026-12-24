// harness/autotest/autotest_scriptgate.cpp -- the script-body gate drill, on each peer that arms it. Two
// signal servers stand in for "one instance of two": their fix verb is refused on one and runs
// on the other, then, with fix running on both, the check it calls on itself and the gamemode's
// calcServerEff it calls through a context switch are refused for one box by instance and by
// caller, and the ubergraph entry a sendName event reaches through a local final call is read
// with its entry-point argument and its caller. Every refusal has a state observable outside the
// gate (the break flag, an efficiency sentinel) or, for the two Blueprint-internal routes, the
// post callback that only a run body reaches. A negative arm shows the same verb running once
// the watch is gone. The arms that need fix to run are the host's: a client's own fix is its server
// lane's to refuse. A class arm watches the day-night cycle's and the wind's ReceiveTick by class and
// name over real ticks, beside an unscoped watch on the same name that sees every class's; an undeclared arm
// watches a name the cycle's class does not declare, which is live at its registration, then judged dead and
// stays dead; registration from threads, and its cost, are measured beside it. The gate's
// tally is read across the passes alone, since a peer's own lanes refuse bodies of their own. Armed by script_gate_drill=on;
// the lines are tagged [SCRIPTGATE]. The undeclared arm ends on the gate's judge observer; settle is autotest_scriptgate_settle.cpp.

#include "harness/autotest.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/actor_end_play.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <functional>
#include <thread>
#include <vector>

namespace harness::autotest {
namespace {

namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace SG = ue_wrap::script_gate;
namespace SB = ue_wrap::serverbox;

constexpr DWORD kWorldWaitMs = 240'000;
constexpr DWORD kPollMs = 2000;
constexpr int   kTagFix = 1, kTagCheck = 2, kTagCalc = 3, kTagUber = 4, kTagHealth = 5;
constexpr int   kTagScopedCycle = 6, kTagScopedWind = 7, kTagPlainTick = 8, kTagRetireFirst = 9,
                kTagUndeclared = 10, kTagThreadReg = 11, kTagRaceReg = 12, kTagCost = 13;
constexpr int   kSendNameEntry = 3501;   // the ubergraph entry sendName's stub names
constexpr float kSentinel = -1.0f;       // no efficiency the game computes is negative

// The watched functions, as rows: the class is the run-time class of a live box (or of the gamemode).
UE_FACT_FN(kRowFix, "dev.autotest_scriptgate", L"serverBox_C", L"fix", RuntimeClass);
UE_FACT_FN(kRowCheck, "dev.autotest_scriptgate", L"serverBox_C", L"check", RuntimeClass);
UE_FACT_FN(kRowExecuteUbergraphServerBox, "dev.autotest_scriptgate", L"serverBox_C",
           L"ExecuteUbergraph_serverBox", RuntimeClass);
UE_FACT_FN(kRowCountHealth, "dev.autotest_scriptgate", L"serverBox_C", L"countHealth", RuntimeClass);
UE_FACT_FN(kRowCalcServerEff, "dev.autotest_scriptgate", L"mainGamemode_C", L"calcServerEff", RuntimeClass);
UE_FACT_FN(kRowTickCycle, "dev.autotest_scriptgate", L"daynightCycle_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowTickWind, "dev.autotest_scriptgate", L"directionalWind_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowTickPlain, "dev.autotest_scriptgate", nullptr, L"ReceiveTick", AnyClass);
// A name the cycle's class does not declare: the arm that proves such a watch is judged dead. The
// reference table records it absent, so the census reads it known-gone.
UE_FACT_FN(kRowNoSuchTick, "dev.autotest_scriptgate", L"daynightCycle_C", L"ReceiveTick_NoSuchFunction", Declared);

// The drill's state, written on the game thread only.
void* g_boxA = nullptr;
void* g_boxB = nullptr;
ue_wrap::facts::Resolved g_rFix, g_rCheck, g_rCalc, g_rUber, g_rHealth;
void* g_fnFix = nullptr;
void* g_fnCheck = nullptr;
void* g_fnCalc = nullptr;
void* g_fnUber = nullptr;
void* g_fnSendName = nullptr;
void* g_fnHealth = nullptr;
int32_t g_entryOff = -1;
int32_t g_healthOff = -1;
int32_t g_healthSeen = -12345;   // what the post callback read through the out-parameter record
const std::uint8_t* g_healthPtr = nullptr;   // where the record pointed
bool g_cancelFixOnA = false;
bool g_cancelCheckOnA = false;
bool g_cancelCalcFromA = false;
bool g_cancelUberOnA = false;

// The watched functions belong to the class, so every signal server in the world reaches them;
// only the two drill boxes are tallied, the rest are counted as other and always run.
struct Counts {
    int preA = 0, preB = 0, postA = 0, postB = 0;
    int fromFix = 0;        // pre fires whose caller frame is fix on the same box
    int fromEngine = 0;     // pre fires with no caller frame (ProcessEvent)
    int callerMismatch = 0; // a caller frame that is neither
    int other = 0;          // calls on or from a box that is not A or B, or another ubergraph entry
    int entryOk = 0;        // ubergraph pre fires with the sendName entry and sendName as the caller
};
Counts g_fix, g_check, g_calc, g_uber;

bool IsDrillBox(void* o) { return o == g_boxA || o == g_boxB; }

void Tally(Counts& c, const SG::Call& call, bool post) {
    if (!IsDrillBox(call.object)) { ++c.other; return; }
    const bool a = call.object == g_boxA;
    if (post) { (a ? c.postA : c.postB)++; return; }
    (a ? c.preA : c.preB)++;
    if (!call.callerFunction) ++c.fromEngine;
    else if (call.callerFunction == g_fnFix && call.callerObject == call.object) ++c.fromFix;
    else ++c.callerMismatch;
}

// The fix arm refuses only the drill's own reflected call on A: a game-made fix on A stays the
// game's.
SG::Verdict PreFix(const SG::Call& call) {
    Tally(g_fix, call, false);
    const bool ours = call.object == g_boxA && call.fromOurCode;
    return (g_cancelFixOnA && ours) ? SG::Verdict::Cancel : SG::Verdict::Run;
}
void PostFix(const SG::Call& call) { Tally(g_fix, call, true); }

SG::Verdict PreCheck(const SG::Call& call) {
    Tally(g_check, call, false);
    const bool fromFixOnA = call.object == g_boxA && call.callerFunction == g_fnFix;
    return (g_cancelCheckOnA && fromFixOnA) ? SG::Verdict::Cancel : SG::Verdict::Run;
}
void PostCheck(const SG::Call& call) { Tally(g_check, call, true); }

// calcServerEff runs on the gamemode: the instance is never a box, so the arm keys on the
// CALLER, which is the box whose fix called it.
SG::Verdict PreCalc(const SG::Call& call) {
    if (!IsDrillBox(call.callerObject)) { ++g_calc.other; return SG::Verdict::Run; }
    const bool a = call.callerObject == g_boxA;
    (a ? g_calc.preA : g_calc.preB)++;
    if (call.callerFunction == g_fnFix) ++g_calc.fromFix; else ++g_calc.callerMismatch;
    return (g_cancelCalcFromA && a) ? SG::Verdict::Cancel : SG::Verdict::Run;
}
void PostCalc(const SG::Call& call) {
    if (!IsDrillBox(call.callerObject)) return;
    (call.callerObject == g_boxA ? g_calc.postA : g_calc.postB)++;
}

// The ubergraph arm counts only the entry the sendName stub names: a box's own latent resumes
// re-enter the ubergraph at other entries throughout, and those always run.
int32_t EntryOf(const SG::Call& call) {
    if (g_entryOff < 0 || !call.locals) return -1;
    int32_t entry = 0;
    std::memcpy(&entry, call.locals + g_entryOff, sizeof(entry));
    return entry;
}
SG::Verdict PreUber(const SG::Call& call) {
    if (EntryOf(call) != kSendNameEntry) { ++g_uber.other; return SG::Verdict::Run; }
    Tally(g_uber, call, false);
    if (IsDrillBox(call.object) && call.callerFunction == g_fnSendName && call.callerObject == call.object)
        ++g_uber.entryOk;
    return (g_cancelUberOnA && call.object == g_boxA) ? SG::Verdict::Cancel : SG::Verdict::Run;
}
void PostUber(const SG::Call& call) {
    if (EntryOf(call) != kSendNameEntry) return;
    Tally(g_uber, call, true);
}

// The out-parameter arm: after countHealth runs, its `health` out parameter is read through the
// frame's out-parameter record, which points at the caller's storage, and must equal what the
// caller's frame reads back.
void PostHealth(const SG::Call& call) {
    if (!IsDrillBox(call.object)) return;
    if (const std::uint8_t* p = SG::OutParamPtr(call, g_healthOff)) {
        g_healthPtr = p;
        std::memcpy(&g_healthSeen, p, sizeof(g_healthSeen));
    }
}

// The class arm. ReceiveTick is owned by many classes; a watch scoped to the day-night cycle and one
// scoped to the wind must call back for their own class's body only, and an unscoped watch on the
// same name, the control, counts every class's in the same window. The counters move only while
// the arm is on, which is switched on the game thread so no callback of one tick sees half of it.
const wchar_t* const kCycleName = L"daynightCycle_C";
const wchar_t* const kWindName  = L"directionalWind_C";
bool g_classArmOn = false;
struct ClassArm { int scoped = 0, scopedForeign = 0, plain = 0; };
ClassArm g_cycleArm, g_windArm;
int g_plainOther = 0;   // unscoped fires on a body neither class owns

bool OwnedBy(const SG::Call& call, const wchar_t* cls) {
    void* owner = R::OuterOf(call.function);
    return owner && R::NameEquals(R::NameOf(owner), cls);
}
void PostScopedCycle(const SG::Call& call) {
    if (!g_classArmOn) return;
    ++g_cycleArm.scoped;
    if (!OwnedBy(call, kCycleName)) ++g_cycleArm.scopedForeign;
}
void PostScopedWind(const SG::Call& call) {
    if (!g_classArmOn) return;
    ++g_windArm.scoped;
    if (!OwnedBy(call, kWindName)) ++g_windArm.scopedForeign;
}
void PostNothing(const SG::Call&) {}

// Counts the enabled watches of one tag (script_gate::DebugForEachWatch), the records a row's registrations left.
struct TagCount { int tag; int n; };
void CountTag(void* ctx, void*, const wchar_t*, const wchar_t*, int tag) {
    auto* c = static_cast<TagCount*>(ctx);
    if (tag == c->tag) ++c->n;
}

void PostPlainTick(const SG::Call& call) {
    if (!g_classArmOn) return;
    if (OwnedBy(call, kCycleName)) ++g_cycleArm.plain;
    else if (OwnedBy(call, kWindName)) ++g_windArm.plain;
    else ++g_plainOther;
}

// Run `fn` on the game thread and wait for it; false when the pump never ran it.
bool OnGameThread(std::function<void()> fn) {
    std::atomic<bool> done{false};
    GT::Post([&] { fn(); done.store(true, std::memory_order_release); });
    for (int i = 0; i < 300 && !done.load(std::memory_order_acquire); ++i) ::Sleep(100);
    return done.load(std::memory_order_acquire);
}

bool CallVerb(void* box, void* fn) {
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(box, f);
}

bool CallSendName(void* box) {
    ue_wrap::ParamFrame f(g_fnSendName);
    if (!f.valid()) return false;
    const R::FName n = ue_wrap::fname_utils::StringToFName(L"scriptgate");
    return f.Set<R::FName>(L"name", n) && ue_wrap::Call(box, f);
}

float EfficiencyCalc() {
    SB::Aggregates a;
    return SB::ReadAggregates(a) ? a.efficiencyCalc : -2.0f;
}

bool Resolve() {
    std::vector<SB::FarmBox> boxes;
    SB::ReadFarm(boxes);
    if (boxes.size() < 2 || !SB::EnsureBreakResolved()) return false;
    // A box that has not begun play would overwrite the drill's state with its own begin-play's.
    if (!ue_wrap::actor_end_play::HasBegunPlay(boxes[0].box) || !ue_wrap::actor_end_play::HasBegunPlay(boxes[1].box))
        return false;
    g_boxA = boxes[0].box;
    g_boxB = boxes[1].box;
    void* cls = R::ClassOf(g_boxA);
    void* gm = R::FindObjectByClass(L"mainGamemode_C");
    void* gmCls = gm ? R::ClassOf(gm) : nullptr;
    if (!cls || !gmCls) return false;
    g_rFix = ue_wrap::facts::ResolveOn(kRowFix, cls);
    g_rCheck = ue_wrap::facts::ResolveOn(kRowCheck, cls);
    g_rUber = ue_wrap::facts::ResolveOn(kRowExecuteUbergraphServerBox, cls);
    g_rCalc = ue_wrap::facts::ResolveOn(kRowCalcServerEff, gmCls);
    g_rHealth = ue_wrap::facts::ResolveOn(kRowCountHealth, cls);
    g_fnFix = g_rFix.Fn();
    g_fnCheck = g_rCheck.Fn();
    g_fnUber = g_rUber.Fn();
    g_fnSendName = R::FindFunction(cls, L"sendName");
    g_fnCalc = g_rCalc.Fn();
    g_fnHealth = g_rHealth.Fn();
    g_entryOff = g_fnUber ? R::FindParamOffset(g_fnUber, L"EntryPoint") : -1;
    g_healthOff = g_fnHealth ? R::FindParamOffset(g_fnHealth, L"health") : -1;
    return g_fnFix && g_fnCheck && g_fnUber && g_fnSendName && g_fnCalc && g_fnHealth &&
           g_entryOff >= 0 && g_healthOff >= 0;
}

// The judge task's answer for the undeclared arm's watch, given by the gate's dev observer on the game thread: 0 none yet,
// 1 judged live, 2 judged dead.
std::atomic<int> g_undeclaredJudged{0};
void OnJudged(const wchar_t*, const wchar_t* name, int tag, bool dead) {
    if (tag == kTagUndeclared && name && std::wcscmp(name, kRowNoSuchTick.Name()) == 0)
        g_undeclaredJudged.store(dead ? 2 : 1, std::memory_order_release);
}

// invalid counts a measure that never happened (an event that did not come within its bound): never a pass or a fail.
struct Verdict { int pass = 0, fail = 0, invalid = 0; };
void Check(Verdict& v, bool ok, const char* what) {
    (ok ? v.pass : v.fail)++;
    UE_LOGI("[SCRIPTGATE] %s -- %s", ok ? "ok  " : "FAIL", what);
}

}  // namespace

void RunScriptGateDrill() {
    if (!SG::IsInstalled()) {
        UE_LOGW("[SCRIPTGATE] the gate is not installed -- nothing to drill (FAIL)");
        UE_LOGI("script_gate_drill: VERDICT FAIL (not installed)");
        UE_LOGI("script_gate_drill: DONE (%s)", IsClientRole() ? "client" : "host");
        return;
    }
    DWORD waited = 0;
    bool resolved = false;
    while (!resolved && waited < kWorldWaitMs) {
        OnGameThread([&] { resolved = Resolve(); });
        if (!resolved) { ::Sleep(kPollMs); waited += kPollMs; }
    }
    if (!resolved) {
        UE_LOGW("[SCRIPTGATE] INCONCLUSIVE -- no two signal servers with the break group resolved "
                "within %lu s", static_cast<unsigned long>(kWorldWaitMs / 1000));
        UE_LOGI("script_gate_drill: DONE (%s)", IsClientRole() ? "client" : "host");
        return;
    }
    Verdict v;
    SB::Aggregates base{};

    OnGameThread([&] {
        SB::ReadAggregates(base);
        SG::Acquire("the script gate drill");
        UE_LOGI("[SCRIPTGATE] boxes A=%p B=%p fix=%p check=%p calc=%p uber=%p (EntryPoint@%d) sendName=%p",
                g_boxA, g_boxB, g_fnFix, g_fnCheck, g_fnCalc, g_fnUber, g_entryOff, g_fnSendName);
        // One game-thread task from here to the tally check: only bodies the drill's calls reach run.
        const unsigned long long cancelledBefore = SG::GetStats().cancelled;

        // A client's own fix is its server lane's to refuse (coop/interactables/serverbox_sync: a repair is the
        // host's), so the arms that need fix to run -- the first two passes and the negative arm -- are the host's.
        const bool fixArms = !IsClientRole();
        if (!fixArms) UE_LOGI("[SCRIPTGATE] the fix arms are the host's: this client's server lane refuses its fix");
        if (fixArms) {
            // Pass 1: the ProcessEvent route, refused per instance. Both boxes broken; fix on A is
            // refused, fix on B runs; the break flag is the observable.
            g_cancelFixOnA = true;
            Check(v, SG::Watch(g_rFix, kTagFix, &PreFix, &PostFix), "watch fix");
            SB::ApplyBreak(g_boxA, true);
            SB::ApplyBreak(g_boxB, true);
            Check(v, CallVerb(g_boxA, g_fnFix), "pass1: fix(A) dispatched");
            Check(v, SB::ReadIsBroken(g_boxA), "pass1: A stays broken -- fix(A) was refused (state)");
            Check(v, g_fix.preA == 1 && g_fix.postA == 0, "pass1: fix(A) pre fired once, post never");
            Check(v, CallVerb(g_boxB, g_fnFix), "pass1: fix(B) dispatched");
            Check(v, !SB::ReadIsBroken(g_boxB), "pass1: B repaired -- fix(B) ran (state)");
            Check(v, g_fix.preB == 1 && g_fix.postB == 1, "pass1: fix(B) pre and post fired once");
            Check(v, g_fix.fromEngine == 2, "pass1: both fix calls arrived with no caller frame (ProcessEvent)");
            g_cancelFixOnA = false;
            Check(v, SG::Unwatch(g_rFix, kTagFix, &PreFix, &PostFix), "unwatch fix");

            // Pass 2: fix runs on both; the check it calls on itself (a local virtual call) is refused
            // for A by instance and caller, and the gamemode's calcServerEff it calls through a
            // context switch is refused for A by caller alone. The efficiency sentinel is the
            // observable for the second; the first is a post callback only a run body reaches.
            g_cancelCheckOnA = true;
            g_cancelCalcFromA = true;
            Check(v, SG::Watch(g_rCheck, kTagCheck, &PreCheck, &PostCheck), "watch check");
            Check(v, SG::Watch(g_rCalc, kTagCalc, &PreCalc, &PostCalc), "watch calcServerEff");
            SB::ApplyBreak(g_boxA, true);   // each apply calls check() through ProcessEvent
            SB::ApplyBreak(g_boxB, true);
            const int checkEngineBefore = g_check.fromEngine;
            Check(v, checkEngineBefore == 2 && g_check.postA == 1 && g_check.postB == 1,
                  "pass2: the two applies reached check with no caller frame, and ran");
            SB::Aggregates s = base; s.efficiencyCalc = kSentinel; SB::WriteAggregates(s);
            Check(v, CallVerb(g_boxA, g_fnFix), "pass2: fix(A) dispatched");
            Check(v, !SB::ReadIsBroken(g_boxA), "pass2: fix(A) ran (its own body was not refused)");
            Check(v, g_check.preA == 2 && g_check.postA == 1 && g_check.fromFix == 1,
                  "pass2: check from fix(A) fired pre, was refused, post never (bookkeeping)");
            Check(v, g_calc.preA == 1 && g_calc.postA == 0 && g_calc.fromFix == 1,
                  "pass2: calcServerEff from fix(A) fired pre with fix as caller, was refused");
            Check(v, EfficiencyCalc() == kSentinel, "pass2: the efficiency sentinel survived fix(A) (state)");
            Check(v, CallVerb(g_boxB, g_fnFix), "pass2: fix(B) dispatched");
            Check(v, g_check.preB == 2 && g_check.postB == 2 && g_check.fromFix == 2,
                  "pass2: check from fix(B) fired pre and post (ran)");
            Check(v, g_calc.preB == 1 && g_calc.postB == 1 && g_calc.fromFix == 2,
                  "pass2: calcServerEff from fix(B) ran");
            Check(v, EfficiencyCalc() != kSentinel, "pass2: fix(B) recomputed the efficiency (state)");
            Check(v, g_check.callerMismatch == 0 && g_calc.callerMismatch == 0, "pass2: every caller frame named fix");
            g_cancelCheckOnA = false;
            g_cancelCalcFromA = false;
            Check(v, SG::Unwatch(g_rCheck, kTagCheck, &PreCheck, &PostCheck), "unwatch check");
            Check(v, SG::Unwatch(g_rCalc, kTagCalc, &PreCalc, &PostCalc), "unwatch calcServerEff");
        }

        // Pass 3: the ubergraph through a local final call from the sendName stub, with its
        // entry-point argument read off the frame; refused for A.
        g_cancelUberOnA = true;
        Check(v, SG::Watch(g_rUber, kTagUber, &PreUber, &PostUber), "watch ExecuteUbergraph_serverBox");
        Check(v, CallSendName(g_boxA), "pass3: sendName(A) dispatched");
        Check(v, CallSendName(g_boxB), "pass3: sendName(B) dispatched");
        Check(v, g_uber.preA == 1 && g_uber.preB == 1, "pass3: the sendName entry fired once per box");
        Check(v, g_uber.entryOk == 2, "pass3: EntryPoint read as 3501 with sendName as the caller, twice");
        Check(v, g_uber.postA == 0 && g_uber.postB == 1, "pass3: A's entry refused (no post), B's ran");
        g_cancelUberOnA = false;
        Check(v, SG::Unwatch(g_rUber, kTagUber, &PreUber, &PostUber), "unwatch the ubergraph");

        // The out-parameter arm: countHealth writes its answer into the caller's storage, and
        // the post callback reads it through the frame's record.
        Check(v, SG::Watch(g_rHealth, kTagHealth, nullptr, &PostHealth), "watch countHealth");
        {
            ue_wrap::ParamFrame f(g_fnHealth);
            const bool ran = f.valid() && ue_wrap::Call(g_boxA, f);
            const int32_t back = f.Get<int32_t>(L"health");
            // The record must point INTO the caller's frame: a callee-side copy or any zeroed
            // memory would also read 0 on an empty box, so the address is the check, not the value.
            const std::uint8_t* ours = f.data() ? static_cast<const std::uint8_t*>(f.data()) + f.ParamOffset(L"health") : nullptr;
            Check(v, ran, "out-param: countHealth(A) dispatched");
            Check(v, g_healthPtr != nullptr && g_healthPtr == ours,
                  "out-param: the record points at the caller's own frame slot");
            Check(v, g_healthSeen != -12345 && g_healthSeen == back,
                  "out-param: the value read through the record equals the caller's");
            UE_LOGI("[SCRIPTGATE] countHealth(A): caller read %d, the record read %d", back, g_healthSeen);
        }
        Check(v, SG::Unwatch(g_rHealth, kTagHealth, nullptr, &PostHealth), "unwatch countHealth");

        if (fixArms) {
            // The negative arm: no watch, the same verb, the same box -- it must run, and the retired
            // watch must not see it (the count is taken BEFORE the call).
            SB::ApplyBreak(g_boxA, true);
            const int fixPreBefore = g_fix.preA;
            Check(v, CallVerb(g_boxA, g_fnFix), "negative: fix(A) dispatched with no watch");
            Check(v, !SB::ReadIsBroken(g_boxA), "negative: A repaired -- nothing refused without a watch");
            Check(v, g_fix.preA == fixPreBefore, "negative: the retired watch did not fire");
        }

        const SG::Stats st = SG::GetStats();
        // The passes' refusals: fix(A), check and calcServerEff from fix(A), A's ubergraph entry; a client runs the last.
        const unsigned long long refusals = fixArms ? 4 : 1;
        Check(v, st.cancelled - cancelledBefore == refusals, "the gate's own tally counted the passes' refusals");
        UE_LOGI("[SCRIPTGATE] other-box traffic through the watched functions: fix=%d check=%d calc=%d "
                "ubergraph(other entries)=%d -- all ran", g_fix.other, g_check.other, g_calc.other, g_uber.other);
        Check(v, st.offGameThread == 0, "no watched body was reached off the game thread");
        Check(v, st.faults == 0, "no callback faulted");
        SB::WriteAggregates(base);   // the farm's totals as they were before the drill
    });

    // The class arm, over the world's own ticks: registered, live once both of its names are judged,
    // counted for three seconds.
    bool watched = false;
    OnGameThread([&] {
        watched = SG::WatchName(kRowTickCycle, kTagScopedCycle, nullptr, &PostScopedCycle) &&
                  SG::WatchName(kRowTickWind, kTagScopedWind, nullptr, &PostScopedWind) &&
                  SG::WatchName(kRowTickPlain, kTagPlainTick, nullptr, &PostPlainTick);
    });
    Check(v, watched, "class arm: the two scoped watches and the control registered");
    // A name watch is settled when WatchName returns: no wait for it to go live.
    const bool live = SG::NameWatchLive(kRowTickCycle, kTagScopedCycle) &&
                      SG::NameWatchLive(kRowTickWind, kTagScopedWind) &&
                      SG::NameWatchLive(kRowTickPlain, kTagPlainTick);
    Check(v, live, "class arm: all three watches live at their registration");
    OnGameThread([] { g_classArmOn = true; });
    ::Sleep(3000);
    OnGameThread([&] {
        g_classArmOn = false;
        UE_LOGI("[SCRIPTGATE] class arm over 3 s: cycle scoped=%d (foreign %d) unscoped=%d; wind scoped=%d "
                "(foreign %d) unscoped=%d; unscoped on other classes=%d",
                g_cycleArm.scoped, g_cycleArm.scopedForeign, g_cycleArm.plain, g_windArm.scoped,
                g_windArm.scopedForeign, g_windArm.plain, g_plainOther);
        Check(v, g_cycleArm.scoped > 0 && g_cycleArm.scopedForeign == 0,
              "class arm: the cycle's scoped watch called back, for the cycle's own body only");
        Check(v, g_windArm.scoped > 0 && g_windArm.scopedForeign == 0,
              "class arm: the wind's scoped watch called back, for the wind's own body only");
        Check(v, g_cycleArm.scoped == g_cycleArm.plain && g_windArm.scoped == g_windArm.plain,
              "class arm: each scoped watch fired exactly as often as the control saw its class");
        Check(v, g_plainOther > 0,
              "class arm: other classes' ReceiveTick bodies ran in the window, and no scoped watch "
              "called back for them");
        Check(v, SG::GetStats().faults == 0, "class arm: no callback faulted");
        // Retired, so every class's ReceiveTick stops being a gate hit for the rest of the process.
        Check(v, SG::UnwatchName(kRowTickCycle, kTagScopedCycle, nullptr, &PostScopedCycle) &&
                 SG::UnwatchName(kRowTickWind, kTagScopedWind, nullptr, &PostScopedWind) &&
                 SG::UnwatchName(kRowTickPlain, kTagPlainTick, nullptr, &PostPlainTick),
              "class arm: the three watches retired");
        Check(v, !SG::NameWatchLive(kRowTickCycle, kTagScopedCycle) &&
                 !SG::NameWatchLive(kRowTickPlain, kTagPlainTick),
              "class arm: a retired watch reads as not live");
    });

    // A watch retired right after its registration keeps its record: watching it again is live at once.
    OnGameThread([&] {
        const bool reg = SG::WatchName(kRowTickCycle, kTagRetireFirst, nullptr, &PostNothing);
        const bool retired = SG::UnwatchName(kRowTickCycle, kTagRetireFirst, nullptr, &PostNothing);
        const bool stayedRetired = !SG::NameWatchLive(kRowTickCycle, kTagRetireFirst);
        const bool again = SG::WatchName(kRowTickCycle, kTagRetireFirst, nullptr, &PostNothing);
        const bool liveAtOnce = SG::NameWatchLive(kRowTickCycle, kTagRetireFirst);
        Check(v, reg && retired && stayedRetired, "retire first: a retired watch reads not live");
        Check(v, again && liveAtOnce, "retire first: watching it again is live at once");
        SG::UnwatchName(kRowTickCycle, kTagRetireFirst, nullptr, &PostNothing);
    });

    // A Declared watch is live at its registration whether its class declares the function or not; the class is
    // judged by a posted task once it is loaded, and one that lacks the function marks the watch dead.
    // The judge's answer is the event: the gate's dev observer says it, and the wait below ends on it; its bound says INVALID.
    SG::DevSetJudgeObserver(&OnJudged);
    bool undeclaredLiveAtCall = false;
    OnGameThread([&] {
        undeclaredLiveAtCall = SG::WatchName(kRowNoSuchTick, kTagUndeclared, nullptr, &PostNothing) &&
                               SG::NameWatchLive(kRowNoSuchTick, kTagUndeclared);
    });
    Check(v, undeclaredLiveAtCall, "undeclared: a Declared watch is live at its registration");
    for (int i = 0; i < 50 && g_undeclaredJudged.load(std::memory_order_acquire) == 0; ++i) ::Sleep(100);
    const int judged = g_undeclaredJudged.load(std::memory_order_acquire);
    SG::DevSetJudgeObserver(nullptr);
    if (judged == 0) {
        ++v.invalid;
        UE_LOGW("[SCRIPTGATE] INVALID -- the judge task never answered for the undeclared watch within 5 s");
    } else {
        Check(v, judged == 2, "undeclared: the judge task marks a watch dead when its class lacks the function");
        bool againAccepted = true;
        OnGameThread([&] { againAccepted = SG::WatchName(kRowNoSuchTick, kTagUndeclared, nullptr, &PostNothing); });
        Check(v, !againAccepted && !SG::NameWatchLive(kRowNoSuchTick, kTagUndeclared),
              "undeclared: watching a dead watch again is refused and it stays dead");
    }

    // Registration off the game thread mints at the call: the watch is live when WatchName returns, and two threads
    // registering one row leave one record, both told live.
    bool fromThread = false;
    std::thread([&] {
        fromThread = SG::WatchName(kRowTickWind, kTagThreadReg, nullptr, &PostNothing) &&
                     SG::NameWatchLive(kRowTickWind, kTagThreadReg);
    }).join();
    Check(v, fromThread, "thread: a registration from a std::thread is live when WatchName returns");
    std::atomic<bool> go{false};
    bool raceA = false, raceB = false;
    std::thread ta([&] { while (!go.load()) {} raceA = SG::WatchName(kRowTickWind, kTagRaceReg, nullptr, &PostNothing); });
    std::thread tb([&] { while (!go.load()) {} raceB = SG::WatchName(kRowTickWind, kTagRaceReg, nullptr, &PostNothing); });
    go.store(true);
    ta.join();
    tb.join();
    TagCount race{kTagRaceReg, 0};
    OnGameThread([&] { SG::DebugForEachWatch(&CountTag, &race); });
    Check(v, raceA && raceB && race.n == 1 && SG::NameWatchLive(kRowTickWind, kTagRaceReg),
          "race: two concurrent registrations of one row leave one live record");

    // What a registration costs: the first one of a row mints and records, a repeat of it only finds the record.
    using Clock = std::chrono::steady_clock;
    const auto c0 = Clock::now();
    SG::WatchName(kRowTickWind, kTagCost, nullptr, &PostNothing);
    const auto c1 = Clock::now();
    constexpr int kRepeats = 1000;
    for (int i = 0; i < kRepeats; ++i) SG::WatchName(kRowTickWind, kTagCost, nullptr, &PostNothing);
    const auto c2 = Clock::now();
    UE_LOGI("script_gate: WatchName cost first=%lld repeat=%lld",
            static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(c1 - c0).count()),
            static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(c2 - c1).count() / kRepeats));
    SG::UnwatchName(kRowTickWind, kTagThreadReg, nullptr, &PostNothing);
    SG::UnwatchName(kRowTickWind, kTagRaceReg, nullptr, &PostNothing);
    SG::UnwatchName(kRowTickWind, kTagCost, nullptr, &PostNothing);

    // The tax base over a five-second window with counting armed.
    SG::SetPerfCounting(true);
    SG::Stats t0 = SG::GetStats();
    ::Sleep(5000);
    SG::Stats t1 = SG::GetStats();
    SG::SetPerfCounting(false);
    UE_LOGI("[SCRIPTGATE] script bodies over 5 s: %llu (%llu on the game thread) = %.0f/s",
            t1.calls - t0.calls, t1.callsGameThread - t0.callsGameThread,
            static_cast<double>(t1.calls - t0.calls) / 5.0);
    OnGameThread([] { SG::Release("the script gate drill"); });

    UE_LOGI("script_gate_drill: VERDICT %s (%d checks passed, %d failed, %d not measured)",
            v.fail != 0 ? "FAIL" : v.invalid != 0 ? "INVALID" : "PASS", v.pass, v.fail, v.invalid);
    UE_LOGI("script_gate_drill: DONE (%s)", IsClientRole() ? "client" : "host");
}

DWORD WINAPI ScriptGateDrillThread(LPVOID) {
    if (coop::config::ResolveEnum(::coop::config_registry::rows::script_gate_drill) == "settle")
        RunScriptGateSettleDrill();
    else
        RunScriptGateDrill();
    return 0;
}

}  // namespace harness::autotest
