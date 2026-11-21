// coop/dev/build_state_probe_watch.cpp -- the building-state probe's watches: the nail's bodies, before and after each
// runs, and the finish of any nail-family spawn; each fires one ordered line and cancels nothing. See
// coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/net/net_clock.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;

UE_FACT_FN(kRowBegin, "build_state_probe", L"nail_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowNailNail, "build_state_probe", L"nail_C", L"nailNail", Declared);
UE_FACT_FN(kRowAttach, "build_state_probe", L"nail_C", L"attach", Declared);
UE_FACT_FN(kRowProcessKeys, "build_state_probe", L"nail_C", L"processKeys", Declared);
UE_FACT_FN(kRowFrameDelay, "build_state_probe", L"nail_C", L"frameDelay", Declared);
UE_FACT_FN(kRowAea, "build_state_probe", L"nail_C", L"aea", Declared);
UE_FACT_FN(kRowAssign, "build_state_probe", L"nail_C", L"assign", Declared);
UE_FACT_FN(kRowAddDamage, "build_state_probe", L"nail_C", L"addDamage", Declared);
// One literal on one line: the fact-row tools read a row's function name from a single string.
UE_FACT_FN(kRowBroken, "build_state_probe", L"nail_C", L"BndEvt__PhysicsConstraint_K2Node_ComponentBoundEvent_0_ConstraintBrokenSignature__DelegateSignature", Declared);
// The nail's end of life: the delegates it holds on its ends' OnDestroyed (d1, d2) and its own destroy body. The product
// holds a row on the last one too; the gate fires every watch of a name, and these cancel nothing.
UE_FACT_FN(kRowD1, "build_state_probe", L"nail_C", L"d1", Declared);
UE_FACT_FN(kRowD2, "build_state_probe", L"nail_C", L"d2", Declared);
UE_FACT_FN(kRowDestroyed, "build_state_probe", L"nail_C", L"ReceiveDestroyed", Declared);
UE_FACT_FN(kRowFinish, "build_state_probe", L"GameplayStatics", L"FinishSpawningActor", Declared);

constexpr int      kTagBase = 0x42535030;   // 'BSP0'; a row's tag is the base plus its index
constexpr uint64_t kRetryMs = 1000;
constexpr int      kFinishTries = 10;

SG::Verdict OnPre(const SG::Call& c);
void OnPost(const SG::Call& c);

struct Row {
    const ue_wrap::facts::Function* row;
    const char*                     name;
    bool                            registered = false;
    bool                            settled = false;
    bool                            live = false;
};

Row g_rows[] = {
    {&kRowBegin, "ReceiveBeginPlay"},    {&kRowNailNail, "nailNail"}, {&kRowAttach, "attach"},
    {&kRowProcessKeys, "processKeys"},   {&kRowFrameDelay, "frameDelay"}, {&kRowAea, "aea"},
    {&kRowAssign, "assign"},             {&kRowAddDamage, "addDamage"},
    {&kRowBroken, "ConstraintBroken"},
    {&kRowD1, "d1"},                     {&kRowD2, "d2"},             {&kRowDestroyed, "ReceiveDestroyed"},
};
constexpr int kAeaIndex = 5;
constexpr int kBrokenIndex = 8;
constexpr int kEndIndex = 9;   // d1, d2, ReceiveDestroyed: the rows NailEnd names, in its order
constexpr int kRowCount = static_cast<int>(sizeof(g_rows) / sizeof(g_rows[0]));

uint64_t g_nextTryMs = 0;
bool     g_statesSaid = false;
bool     g_finishHooked = false;
bool     g_finishSettled = false;
int      g_finishTries = 0;
uint32_t g_brokenFires = 0;
uint32_t g_aeaFires = 0;
uint32_t g_endFires[3] = {};

const char* NameOfTag(int tag) {
    const int i = tag - kTagBase;
    return i >= 0 && i < kRowCount ? g_rows[i].name : "?";
}

void Say(const char* phase, const SG::Call& c) {
    Event("%s %s on %s class=%s ours=%d depth=%d caller=%s: %s", phase, NameOfTag(c.tag), LabelOf(c.object).c_str(),
          ClassOrNull(c.object).c_str(), c.fromOurCode ? 1 : 0, c.depth,
          c.callerFunction ? Narrow(R::ToString(R::NameOf(c.callerFunction))).c_str() : "native",
          NailState(c.object).c_str());
}

SG::Verdict OnPre(const SG::Call& c) {
    const int row = c.tag - kTagBase;
    if (row == kBrokenIndex) ++g_brokenFires;
    if (row == kAeaIndex) ++g_aeaFires;
    if (row >= kEndIndex && row < kEndIndex + 3) ++g_endFires[row - kEndIndex];
    Say("PRE", c);
    return SG::Verdict::Run;
}

void OnPost(const SG::Call& c) { Say("POST", c); }

// The finish of a spawn, after the actor's construction and begin-play and before the spawner's next statement: the
// point a birth seam on this function would see the nail.
void OnFinish(void* /*context*/, void* /*source*/, void* result) {
    if (!result || !R::IsLive(result)) return;
    const std::wstring cls = R::ClassNameOf(result);
    if (cls.compare(0, 5, L"nail_") != 0) return;
    Event("POST FinishSpawningActor on %s class=%s: %s", LabelOf(result).c_str(), Narrow(cls).c_str(),
          NailState(result).c_str());
}

void SayStates() {
    g_statesSaid = true;
    for (const Row& r : g_rows) Info("watch nail_C::%s: %s", r.name, r.live ? "live" : "dead");
    Info("watch FinishSpawningActor post hook: %s", g_finishHooked ? "live" : "dead");
}

}  // namespace

bool InstallWatches() {
    if (g_statesSaid) return true;
    const uint64_t now = coop::net::NowMs();
    if (now < g_nextTryMs) return false;
    g_nextTryMs = now + kRetryMs;
    bool all = true;
    for (int i = 0; i < kRowCount; ++i) {
        Row& r = g_rows[i];
        if (r.settled) continue;
        if (!r.registered) r.registered = SG::WatchName(*r.row, kTagBase + i, &OnPre, &OnPost);
        if (!r.registered) {
            if (SG::IsInstalled()) r.settled = true;   // refused for good: said by the gate, dead here
            else all = false;
            continue;
        }
        SG::ResolvePendingNames();
        if (SG::NameWatchLive(*r.row, kTagBase + i)) r.settled = r.live = true;
        else if (SG::NameWatchSettled(*r.row, kTagBase + i)) r.settled = true;
        else all = false;
    }
    if (!g_finishSettled) {
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowFinish);
        if (fn && ue_wrap::ufunction_hook::InstallPostHook(fn, &OnFinish)) g_finishHooked = g_finishSettled = true;
        else if (++g_finishTries >= kFinishTries) g_finishSettled = true;
        else all = false;
    }
    for (const Row& r : g_rows) all = all && r.settled;
    if (all) SayStates();
    return all;
}

uint32_t BreakBodyFires() { return g_brokenFires; }

uint32_t NailAeaFires() { return g_aeaFires; }

uint32_t NailEndFires(NailEnd which) { return g_endFires[static_cast<int>(which)]; }

}  // namespace coop::dev::build_state_probe::detail
