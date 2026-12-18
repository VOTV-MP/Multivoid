// harness/autotest/autotest_scriptgate_settle.cpp -- the script gate's settle drill (script_gate_drill=settle, the host or a solo
// game): a name watch is settled when WatchName returns, and the typo judgement of a class-scoped watch is a posted task that
// answers when the class loads. One verdict, `rig: VERDICT scriptgate-settle`, three arms on one class the process has not
// loaded (one of the three classes below, measured unloaded at a fresh world; the first the object index does not list):
//   (a) WatchName on the unloaded class returns live, and reads live, at the call: decided there.
//   (b) a misspelled function of that class is live at its registration; the drill loads the class, the judge task marks the
//       watch dead and calls the gate's dev observer (script_gate::DevSetJudgeObserver): decided in that hook.
//   (c) two std::threads WatchName one row at once: both told live, one record (script_gate::DebugForEachWatch): decided at
//       the join of both threads.
// PASS when (a), (b) and (c) held and the judge answered live for the real function of every watch on it. FAIL on the first arm
// that fails, said at once and no later leg run. INVALID when nothing was measured: the world never readied, the gate is not
// installed, every candidate class is loaded already or does not load, or the judge never answered within the bound; a time bound
// says only that.
// Red arm script_gate_settle_red: (b)'s function is spelled correctly, so the judge task answers live for it, and the
// drill says FAIL at that answer, the event the red ends on.

#include "harness/autotest.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>
#include <set>
#include <thread>

namespace harness::autotest {
namespace {

namespace CR = ue_wrap::class_resolve;
namespace GT = ue_wrap::game_thread;
namespace OI = ue_wrap::object_index;
namespace RV = coop::rig_verdict;
namespace SG = ue_wrap::script_gate;

constexpr const char* kVerdict = "scriptgate-settle";
constexpr DWORD kWorldWaitMs = 240'000;   // a world that never readies says INVALID after this
constexpr DWORD kJudgeWaitMs = 60'000;    // a judge task that never answers says INVALID after this
constexpr DWORD kPollMs = 100;
constexpr int   kTagA = 21, kTagB = 22, kTagC = 23;

// The candidate classes, each with a function it declares (read from the lanes that watch them) and a misspelling of it. The
// first whose class the object index does not list is the drill's.
UE_FACT_FN(kRowEgSpawner, "dev.autotest_scriptgate_settle", L"ticker_egSpawner_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowEgSpawnerTypo, "dev.autotest_scriptgate_settle", L"ticker_egSpawner_C", L"ReceiveTick_NoSuchFunction", Declared);
UE_FACT_FN(kRowSpikeWall, "dev.autotest_scriptgate_settle", L"tutorWall_spikes_C", L"runTrigger", Declared);
UE_FACT_FN(kRowSpikeWallTypo, "dev.autotest_scriptgate_settle", L"tutorWall_spikes_C", L"runTrigger_NoSuchFunction", Declared);
UE_FACT_FN(kRowOpenLevel, "dev.autotest_scriptgate_settle", L"trigger_openLevel_C", L"runTrigger", Declared);
UE_FACT_FN(kRowOpenLevelTypo, "dev.autotest_scriptgate_settle", L"trigger_openLevel_C", L"runTrigger_NoSuchFunction", Declared);

struct Cand {
    const ue_wrap::facts::Function* real;
    const ue_wrap::facts::Function* typo;
};
const Cand kCands[] = {{&kRowEgSpawner, &kRowEgSpawnerTypo}, {&kRowSpikeWall, &kRowSpikeWallTypo}, {&kRowOpenLevel, &kRowOpenLevelTypo}};

const Cand*      g_cand = nullptr;
bool             g_red = false;
std::atomic<int> g_answered{0};   // bit per tag the judge task has answered for: A 1, B 2, C 4
std::atomic<bool> g_ended{false};
std::atomic<bool> g_legsDone{false};   // (a), (b)'s registrations and (c) have been decided: the observer may now say PASS

void PostNothing(const SG::Call&) {}

// One verdict: the first caller says it, any later one (the observer on the game thread and the legs on this thread meet) is told no.
void End(RV::Outcome o, const char* why) {
    if (g_ended.exchange(true)) return;
    RV::Say(kVerdict, o, "%s", why);
}

constexpr const char* kPassText = "(a) live at the call, (b) the misspelled function judged dead on the class's load, (c) one record and "
                                  "both threads told live";

// The gate's judge task answered for a class-scoped watch: the event the (b) arm is decided on, and the one that tells (a) and (c)
// their real function was not marked dead after the load.
void OnJudged(const wchar_t* className, const wchar_t* name, int tag, bool dead) {
    if (!g_cand || g_ended.load(std::memory_order_acquire) || !className || std::wcscmp(className, g_cand->real->Class()) != 0) return;
    if (tag != kTagA && tag != kTagB && tag != kTagC) return;
    UE_LOGI("[SCRIPTGATE-SETTLE] the judge task answered for tag %d, %ls of %ls: %s", tag, name, className, dead ? "dead" : "live");
    char why[300];
    if (tag == kTagB) {
        if (!dead) {
            std::snprintf(why, sizeof(why), "(b) the judge task answered live for %ls of %ls%s", name, className,
                          g_red ? " [red arm: spelled correctly]" : ", a misspelled function");
            End(RV::Outcome::Fail, why);
            return;
        }
    } else if (dead) {
        std::snprintf(why, sizeof(why), "the judge task marked dead %ls of %ls, a function the class declares (tag %d)", name,
                      className, tag);
        End(RV::Outcome::Fail, why);
        return;
    }
    const int bit = tag == kTagA ? 1 : tag == kTagB ? 2 : 4;
    // A class the game itself loaded can be answered for before (c) is decided: PASS waits for the legs, which then say it.
    if ((g_answered.fetch_or(bit) | bit) == 7 && g_legsDone.load()) End(RV::Outcome::Pass, kPassText);
}

struct TagCount { int tag; int n; };
void CountTag(void* ctx, void*, const wchar_t*, const wchar_t*, int tag) {
    auto* c = static_cast<TagCount*>(ctx);
    if (tag == c->tag) ++c->n;
}

// Run `fn` on the game thread and wait for it: the pump's own wait, which cannot hang on a task that died.
template <class F>
bool OnGameThread(F fn) {
    return GT::RunAndWait([&](std::atomic<int>& answer) {
               fn();
               answer.store(1, std::memory_order_release);
           }) == 1;
}

// Whatever way the drill ends, the observer is cleared and the three watches it registered are dropped.
struct Teardown {
    const Cand&                     cand;
    const ue_wrap::facts::Function& rowB;
    ~Teardown() {
        SG::DevSetJudgeObserver(nullptr);
        OnGameThread([&] {
            SG::UnwatchName(*cand.real, kTagA, nullptr, &PostNothing);
            SG::UnwatchName(rowB, kTagB, nullptr, &PostNothing);
            SG::UnwatchName(*cand.real, kTagC, nullptr, &PostNothing);
        });
    }
};

}  // namespace

void RunScriptGateSettleDrill() {
    if (IsClientRole()) {
        UE_LOGI("[SCRIPTGATE-SETTLE] the settle drill is the host's or a solo game's: nothing to do on a client");
        return;
    }
    g_red = coop::config::ResolveFlag(::coop::config_registry::rows::script_gate_settle_red);
    if (!SG::IsInstalled()) { End(RV::Outcome::Invalid, "the script gate is not installed"); return; }

    bool ready = false;
    for (DWORD waited = 0; !ready && waited < kWorldWaitMs; waited += 2000) {
        OnGameThread([&] { ready = coop::players::Registry::Get().Local() && OI::Backlog() == 0; });
        if (!ready) ::Sleep(2000);
    }
    if (!ready) { End(RV::Outcome::Invalid, "the world was not ready within the bound"); return; }

    OnGameThread([&] {
        OI::DrainAll();   // the index holds every class the world loaded, so "not listed" means "not loaded"
        for (const Cand& c : kCands) {
            const bool loaded = OI::ClassByName(c.real->Class()) != nullptr;
            const bool known = CR::KnownAsset(c.real->Class());
            UE_LOGI("[SCRIPTGATE-SETTLE] candidate %ls: %s, %s", c.real->Class(), loaded ? "loaded" : "not loaded",
                    known ? "known to the asset registry" : "unknown to the asset registry");
            if (!loaded && known) { g_cand = &c; break; }
        }
    });
    if (!g_cand) {
        // A measure for the next pick: every class a Declared row names that the world has not loaded and the registry
        // knows, one row each, at most 40.
        OnGameThread([] {
            std::set<std::wstring> seen;
            for (const ue_wrap::facts::Function* r = ue_wrap::facts::First(); r && seen.size() < 40; r = r->Next()) {
                if (r->GetMode() != ue_wrap::facts::Mode::Declared || !r->Class() || !seen.insert(r->Class()).second) continue;
                if (OI::ClassByName(r->Class()) || !CR::KnownAsset(r->Class())) { seen.erase(r->Class()); continue; }
                UE_LOGI("[SCRIPTGATE-SETTLE] not loaded here: %ls::%ls", r->Class(), r->Name());
            }
        });
        End(RV::Outcome::Invalid, "every candidate class is loaded already or unknown to the asset registry");
        return;
    }
    const Cand& cand = *g_cand;
    UE_LOGI("[SCRIPTGATE-SETTLE] class %ls, function %ls, misspelling %ls, red=%d", cand.real->Class(), cand.real->Name(),
            cand.typo->Name(), g_red ? 1 : 0);
    const ue_wrap::facts::Function& rowB = g_red ? *cand.real : *cand.typo;
    const Teardown teardown{cand, rowB};
    SG::DevSetJudgeObserver(&OnJudged);

    // (a) and (b)'s registrations: live at the call, whether the class is loaded or not.
    bool aLive = false, bLive = false;
    if (!OnGameThread([&] {
            aLive = SG::WatchName(*cand.real, kTagA, nullptr, &PostNothing) && SG::NameWatchLive(*cand.real, kTagA);
            bLive = SG::WatchName(rowB, kTagB, nullptr, &PostNothing) && SG::NameWatchLive(rowB, kTagB);
        })) {
        End(RV::Outcome::Invalid, "the game thread never ran the registrations");
        return;
    }
    if (!aLive) { End(RV::Outcome::Fail, "(a) a watch on a class not loaded was not live when WatchName returned"); return; }
    if (!bLive) { End(RV::Outcome::Fail, "(b) a watch on a misspelled function was not live when WatchName returned"); return; }

    // (c): two threads register one row at once.
    std::atomic<bool> go{false};
    bool raceA = false, raceB = false;
    std::thread ta([&] { while (!go.load(std::memory_order_acquire)) std::this_thread::yield(); raceA = SG::WatchName(*cand.real, kTagC, nullptr, &PostNothing); });
    std::thread tb([&] { while (!go.load(std::memory_order_acquire)) std::this_thread::yield(); raceB = SG::WatchName(*cand.real, kTagC, nullptr, &PostNothing); });
    go.store(true, std::memory_order_release);
    ta.join();
    tb.join();
    TagCount race{kTagC, 0};
    bool cLive = false;
    OnGameThread([&] {
        SG::DebugForEachWatch(&CountTag, &race);
        cLive = SG::NameWatchLive(*cand.real, kTagC);
    });
    if (!raceA || !raceB || race.n != 1 || !cLive) {
        char why[200];
        std::snprintf(why, sizeof(why), "(c) two threads registering one row: told %d and %d, %d record(s), live=%d", raceA ? 1 : 0,
                      raceB ? 1 : 0, race.n, cLive ? 1 : 0);
        End(RV::Outcome::Fail, why);
        return;
    }
    // The legs are decided: a class the game loaded meanwhile may already have been answered for, and its PASS is said here.
    g_legsDone.store(true);
    if (g_answered.load() == 7) End(RV::Outcome::Pass, kPassText);

    // The load the judge waits on. The posted tasks of the registrations above run before this one (the queue is FIFO), so the
    // class's groups stand when it loads.
    bool loaded = false;
    OnGameThread([&] {
        const CR::Resolved r = CR::ResolveClass(cand.real->Class(), CR::AnyFamily(), CR::Load::Immediate);
        loaded = r.state == CR::ClassState::Found && r.cls;
        if (loaded) OI::DrainAll();
    });
    if (!loaded) End(RV::Outcome::Invalid, "the candidate class did not load");
    for (DWORD waited = 0; !g_ended.load(std::memory_order_acquire) && waited < kJudgeWaitMs; waited += kPollMs) ::Sleep(kPollMs);
    if (!g_ended.load(std::memory_order_acquire)) End(RV::Outcome::Invalid, "the judge task never answered after the class loaded");
}

}  // namespace harness::autotest
