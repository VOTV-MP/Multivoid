// coop/dev/class_ready_drill.cpp -- see coop/dev/class_ready_drill.h.

// The host CAUSES the event it judges. The class it waits for comes from the game's asset registry (the prop Blueprints under
// /Game/objects/, class_resolve::RegistryClassNames) and is one the object index does not list: such a class is unloaded, and
// the engine's load-class call through class_resolve (Load::Immediate, the same call the class-resolve autotest makes) is what
// loads it. The drill watches the class with class_ready BEFORE the load, so the ready call can only come from the index
// announcing the new class loaded, never from the immediate call a loaded class gets.

// The verdict of the load arm, decided on events:
//   PASS     the ready call came after the load, with the class the load returned.
//   FAIL     the load returned a loaded class and the ready call did not come by the next drain, or came with another class.
//   INVALID  nothing was measured: the world never readied, the registry holds no unloaded prop class, class_ready
//            refused the watch, or none of the candidates loaded. A time bound only says this.

// The unload arm loads a class the same way, watches it as a group, then lets the engine unload it: the engine's own purge
// (ForceGarbageCollection, KismetSystemLibrary::CollectGarbage) is called until the index unlists the class. PASS when the group's
// gone function ran once for that unlisting; FAIL when the class was unlisted and gone never ran (the red arm,
// class_ready_gone_off, suppresses it); INVALID when the engine never unloaded the class, or it did not load.

#include "coop/dev/class_ready_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/class_trip_census.h"
#include "coop/dev/drill_class_pick.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "harness/world_boot.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::class_ready_drill {
namespace {

namespace OI = ue_wrap::object_index;
namespace CR = ue_wrap::class_resolve;
namespace RDY = ue_wrap::class_ready;
namespace WI = ue_wrap::world_identity;
using coop::rig_verdict::Outcome;

constexpr const char* kTag = "classready";
constexpr const char* kUnloadTag = "classready-unload";
constexpr uint64_t    kBoundMs = 300000;   // a world that never readies says INVALID after this; never a pass or a fail
constexpr uint64_t    kUnloadBoundMs = 120000;  // an engine that never unloads the class says INVALID after this
constexpr uint64_t    kGcEveryMs = 2000;   // the purge is asked again this often while the class stays listed
constexpr size_t      kCandidates = 4;     // unloaded classes tried, in registry order, until one loads

enum class Mode : uint8_t { Off, Load, Travel, Unload };

Mode ModeNow() {
    static const Mode mode = [] {
        const std::string v = ::coop::config::ResolveEnum(::coop::config_registry::rows::class_ready_drill);
        return v == "load" ? Mode::Load : v == "travel" ? Mode::Travel : v == "unload" ? Mode::Unload : Mode::Off;
    }();
    return mode;
}

bool     g_done = false, g_started = false;
uint64_t g_startAt = 0;

// What one candidate's group heard: its ready and gone calls, and the class of the last ready. Each candidate has its own (a
// group cannot be removed, so a candidate skipped keeps its group and may be called later: into its own state alone).
struct Heard {
    int         calls = 0;
    int         gones = 0;
    void*       cls = nullptr;
    RDY::Group* group = nullptr;
};
Heard g_heard[kCandidates];

bool OnReady(void* ctx, void* const* classes) {
    Heard* const h = static_cast<Heard*>(ctx);
    ++h->calls;
    h->cls = classes[0];
    return true;
}

void OnGone(void* ctx) { ++static_cast<Heard*>(ctx)->gones; }

void Finish(const char* tag, Outcome o, const char* what) {
    OI::DebugSetAnnounceOff(false);
    RDY::DebugSetGoneOff(false);
    ::coop::rig_verdict::Say(tag, o, "%s", what);
    g_done = true;
}

// One candidate: watched, then loaded. False when the watch was refused (Invalid said) or the candidate was loaded already or did
// not load (the next is tried); true with `*loaded` the class the engine returned, the ready call already drained.
enum class Step : uint8_t { Next, Said, Loaded };
Step WatchAndLoad(const std::wstring& name, size_t slot, bool announceOff, const char* tag, void** loaded) {
    Heard& heard = g_heard[slot];
    const wchar_t* const names[] = {name.c_str()};
    heard.group = RDY::Watch(names, 1, &OnReady, &OnGone, &heard);
    if (!heard.group) {
        Finish(tag, Outcome::Invalid, "class_ready refused the watch");
        return Step::Said;
    }
    if (heard.calls != 0) {
        UE_LOGW("[CLASSREADY] %ls answered at once: it was loaded after all -- skipped", name.c_str());
        return Step::Next;
    }
    OI::DebugSetAnnounceOff(announceOff);
    const CR::Resolved r = CR::ResolveClass(name.c_str(), CR::AnyFamily(), CR::Load::Immediate);
    if (r.state != CR::ClassState::Found || !r.cls) {
        OI::DebugSetAnnounceOff(false);
        UE_LOGW("[CLASSREADY] the load of %ls answered state %d -- skipped", name.c_str(), static_cast<int>(r.state));
        return Step::Next;
    }
    OI::DrainAll();   // the next drain, whatever the load's own drains left
    *loaded = r.cls;
    return Step::Loaded;
}

// The load arm's judgement of one candidate.
bool TryCandidate(const std::wstring& name, size_t slot, bool red) {
    void* cls = nullptr;
    const Step step = WatchAndLoad(name, slot, red, kTag, &cls);
    if (step != Step::Loaded) return step == Step::Said;
    const Heard& heard = g_heard[slot];
    char text[320];
    if (heard.calls > 0 && heard.cls == cls) {
        std::snprintf(text, sizeof(text), "class_ready called back with the loaded %ls (%p) after the load (%d call(s))%s",
                      name.c_str(), cls, heard.calls, red ? " [red arm: announce off]" : "");
        Finish(kTag, Outcome::Pass, text);
    } else if (heard.calls > 0) {
        std::snprintf(text, sizeof(text), "the ready call for %ls came with %p, not the loaded class %p", name.c_str(), heard.cls,
                      cls);
        Finish(kTag, Outcome::Fail, text);
    } else {
        std::snprintf(text, sizeof(text), "the class %ls loaded (%p) and nobody was told: no ready call by the next drain%s",
                      name.c_str(), cls, red ? " [red arm: announce off]" : "");
        Finish(kTag, Outcome::Fail, text);
    }
    return true;
}

void Run() {
    const bool red = ::coop::config::ResolveFlag(::coop::config_registry::rows::class_ready_announce_off);
    OI::DrainAll();   // the index holds every class the world loaded, so "not listed" means not loaded
    size_t registrySize = 0;
    const std::vector<std::wstring> candidates = coop::dev::drill_class_pick::UnloadedPropClasses(kCandidates, &registrySize);
    if (registrySize == 0) { Finish(kTag, Outcome::Invalid, "the asset registry gave no prop class"); return; }
    if (candidates.empty()) { Finish(kTag, Outcome::Invalid, "every prop class of the registry is loaded already"); return; }
    for (size_t slot = 0; slot < candidates.size(); ++slot) {
        UE_LOGI("[CLASSREADY] candidate %ls (registry %zu prop classes, %zu unloaded tried) red=%d", candidates[slot].c_str(),
                registrySize, candidates.size(), red ? 1 : 0);
        if (TryCandidate(candidates[slot], slot, red)) return;
    }
    Finish(kTag, Outcome::Invalid, "none of the unloaded candidates loaded");
}

// ---- the unload arm ----------------------------------------------------------------------------------------------------------
// Loaded and watched as in the load arm, then the engine's purge is asked for until the class is unlisted. The verdict is decided
// at the unlisting (an event): gone ran once, or it did not. The red arm suppresses gone, so the same unlisting says FAIL.

struct Unload {
    bool         loaded = false;
    size_t       slot = 0;
    void*        cls = nullptr;
    uint64_t     listing = 0;     // the listing the load made: the class at `cls` unlisted, or listed anew, answers another number
    uint64_t     loadedAt = 0;
    uint64_t     nextGcAt = 0;
    std::wstring name;
};
Unload g_unload;

void UnloadLoad() {
    const bool red = ::coop::config::ResolveFlag(::coop::config_registry::rows::class_ready_gone_off);
    OI::DrainAll();
    size_t registrySize = 0;
    const std::vector<std::wstring> candidates = coop::dev::drill_class_pick::UnloadedPropClasses(kCandidates, &registrySize);
    if (registrySize == 0) { Finish(kUnloadTag, Outcome::Invalid, "the asset registry gave no prop class"); return; }
    if (candidates.empty()) { Finish(kUnloadTag, Outcome::Invalid, "every prop class of the registry is loaded already"); return; }
    for (size_t slot = 0; slot < candidates.size(); ++slot) {
        void* cls = nullptr;
        const Step step = WatchAndLoad(candidates[slot], slot, false, kUnloadTag, &cls);
        if (step == Step::Said) return;
        if (step == Step::Next) continue;
        const Heard& heard = g_heard[slot];
        if (heard.calls != 1 || heard.cls != cls) {
            Finish(kUnloadTag, Outcome::Invalid, "the load was not announced to the group (the load arm judges that)");
            return;
        }
        g_unload.loaded = true;
        g_unload.slot = slot;
        g_unload.cls = cls;
        g_unload.listing = OI::ClassListingId(cls);
        g_unload.loadedAt = ::GetTickCount64();
        g_unload.nextGcAt = g_unload.loadedAt;
        g_unload.name = candidates[slot];
        RDY::DebugSetGoneOff(red);
        UE_LOGI("[CLASSREADY] unload: %ls loaded (%p, listing %llu), the engine's purge follows red=%d", candidates[slot].c_str(),
                cls, static_cast<unsigned long long>(g_unload.listing), red ? 1 : 0);
        return;
    }
    Finish(kUnloadTag, Outcome::Invalid, "none of the unloaded candidates loaded");
}

void UnloadWait() {
    OI::DrainAll();
    const Heard& heard = g_heard[g_unload.slot];
    const bool unlisted = OI::ClassListingId(g_unload.cls) != g_unload.listing;
    char text[320];
    if (unlisted) {
        const bool red = ::coop::config::ResolveFlag(::coop::config_registry::rows::class_ready_gone_off);
        if (heard.gones == 1 && !RDY::IsReady(heard.group)) {
            std::snprintf(text, sizeof(text), "the engine unloaded %ls and the group's gone ran once, the group is not ready",
                          g_unload.name.c_str());
            Finish(kUnloadTag, Outcome::Pass, text);
        } else {
            std::snprintf(text, sizeof(text), "the class %ls was unlisted and gone ran %d time(s), ready=%d%s",
                          g_unload.name.c_str(), heard.gones, RDY::IsReady(heard.group) ? 1 : 0,
                          red ? " [red arm: gone off]" : "");
            Finish(kUnloadTag, Outcome::Fail, text);
        }
        return;
    }
    const uint64_t now = ::GetTickCount64();
    if (now - g_unload.loadedAt > kUnloadBoundMs) {
        std::snprintf(text, sizeof(text), "the engine did not unload %ls within the bound: it stayed listed", g_unload.name.c_str());
        Finish(kUnloadTag, Outcome::Invalid, text);
        return;
    }
    if (now >= g_unload.nextGcAt) {
        g_unload.nextGcAt = now + kGcEveryMs;
        ue_wrap::engine::ForceGarbageCollection();
    }
}

// ---- the travel arm ----------------------------------------------------------------------------------------------------------
// FAIL when a group is stale after the trip (it still holds a listing that ended) or a function a wrapper keeps is dead, else PASS;
// INVALID when no group held a class that left the index, the world never readied, the trip to the menu never arrived, or the
// save never loaded again. class_trip_red makes each failure: `group` watches the lift's class, loaded anew by every world, with
// a group that hears no class go, `pointer` keeps a function of that class.

constexpr const char* kTravelTag = "classready-travel";

// The classes our class-wait sites name, each read at both world-readies.
constexpr const wchar_t* kWatched[] = {L"mainGamemode_C", L"hook_C",   L"hook_flesh_C", L"rope_C",     L"lib_C",
                                       L"prop_C",         L"analogDScreenTest_C", L"laptop_C", L"serverBox_C", L"ui_menu_C"};
constexpr size_t kWatchedCount = sizeof(kWatched) / sizeof(kWatched[0]);

// Armed: waiting for the host's world. ToMenu: the travel dispatched, waiting for the menu's world. Loading: the save is loading
// again, waiting for the second world. Done: said.
enum class Phase : uint8_t { Armed, ToMenu, Loading, Done };
Phase    g_phase = Phase::Armed;
uint64_t g_phaseAt = 0;

struct ClassSnap {
    void*    cls;
    uint64_t listing;
};
std::vector<RDY::GroupView> g_groups1;
ClassSnap                   g_classes1[kWatchedCount];

// The menu's save load, off the game thread as [dev] menu_autoload's worker is (harness.cpp MenuAutoloadThread): 0 running, 1 in
// gameplay, 2 failed.
std::atomic<int> g_load{0};

DWORD WINAPI LoadWorldThread(LPVOID) {
    g_load.store(harness::world_boot::BootStorySaveBlocking() ? 1 : 2, std::memory_order_release);
    return 0;
}

const char* YN(bool b) { return b ? "y" : "n"; }
unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

std::vector<RDY::GroupView> ReadGroups() {
    std::vector<RDY::GroupView> out;
    RDY::GroupView v{};
    for (size_t i = 0; RDY::GroupAt(i, &v); ++i) out.push_back(v);
    return out;
}

// The names of a group, joined for a log line.
std::string Label(const RDY::GroupView& g) {
    std::string s;
    for (int i = 0; i < g.n; ++i) {
        if (i) s += '+';
        for (const wchar_t* p = g.names[i]; p && *p; ++p) s += static_cast<char>(*p);
    }
    return s;
}

ClassSnap ReadClass(const wchar_t* name) {
    void* const cls = OI::ClassByName(name);
    return ClassSnap{cls, cls ? OI::ClassListingId(cls) : 0};
}

// Whether the listing `listing` of the class at `cls` is gone: a class unlisted, or listed again as a new listing, answers another
// number (object_index::ClassListingId). Nothing was held when `listing` is 0.
bool ListingGone(void* cls, uint64_t listing) { return listing != 0 && (!cls || OI::ClassListingId(cls) != listing); }

// Whether any class a group holds has left the index, or been listed anew, since the group was read.
bool AnyGone(const RDY::GroupView& g) {
    for (int i = 0; i < g.n; ++i)
        if (ListingGone(g.cls[i], g.listing[i])) return true;
    return false;
}

void Invalid(const char* why) {
    g_phase = Phase::Done;
    coop::rig_verdict::Say(kTravelTag, Outcome::Invalid, "%s", why);
}

bool WorldReady() { return coop::players::Registry::Get().Local() && OI::Backlog() == 0; }

// The first world-ready: what every group and the ten classes hold now.
void Snapshot() {
    const std::string red = coop::config::ResolveEnum(coop::config_registry::rows::class_trip_red);
    if (red == "group") {
        // A group of the drill's own, so no wrapper is left holding a class that ended.
        static Heard s_deaf;
        const wchar_t* const names[] = {class_trip_census::kRedClass};
        s_deaf.group = RDY::Watch(names, 1, &OnReady, &OnGone, &s_deaf);
        if (!RDY::IsReady(s_deaf.group)) return Invalid("the red's class is not loaded in the first world");
        RDY::DebugSetDeaf(s_deaf.group);
    }
    g_groups1 = ReadGroups();
    size_t ready = 0;
    for (const RDY::GroupView& g : g_groups1) ready += g.ready ? 1 : 0;
    UE_LOGI("class-ready-travel: before: %zu groups, %zu ready", g_groups1.size(), ready);
    for (size_t i = 0; i < kWatchedCount; ++i) {
        g_classes1[i] = ReadClass(kWatched[i]);
        UE_LOGI("class-ready-travel: before: class %ls ptr %p listing %llu", kWatched[i], g_classes1[i].cls,
                U(g_classes1[i].listing));
    }
    class_trip_census::Before(red == "pointer");
}

// The second world-ready: one line per group the first snapshot held, the ten classes, the totals, the verdict. A group is
// UNLISTED when a class it held before has left the index, RECALLED when it is ready now on listings other than before, STALE
// when it is ready now and a class it holds is no longer listed (a gone that never ran: the defect this arm measures).
void Compare() {
    const std::vector<RDY::GroupView> now = ReadGroups();
    size_t unlisted = 0, recalled = 0, stale = 0;
    for (size_t i = 0; i < g_groups1.size() && i < now.size(); ++i) {
        const RDY::GroupView& a = g_groups1[i];
        const RDY::GroupView& b = now[i];
        bool again = false;
        for (int k = 0; k < b.n; ++k) again = again || b.listing[k] != a.listing[k];
        const bool gone = a.ready && AnyGone(a);
        const bool staleNow = b.ready && AnyGone(b);
        unlisted += gone ? 1 : 0;
        recalled += (b.ready && again) ? 1 : 0;
        stale += staleNow ? 1 : 0;
        UE_LOGI("class-ready-travel: group %s ready %s -> %s unlisted=%s recalled=%s stale=%s group=%zu", Label(a).c_str(),
                YN(a.ready), YN(b.ready), YN(gone), YN(b.ready && again), YN(staleNow), i);
    }
    for (size_t i = 0; i < kWatchedCount; ++i) {
        const ClassSnap b = ReadClass(kWatched[i]);
        UE_LOGI("class-ready-travel: class %ls ptr %p -> %p listing %llu -> %llu unlisted=%s", kWatched[i], g_classes1[i].cls, b.cls,
                U(g_classes1[i].listing), U(b.listing), YN(ListingGone(g_classes1[i].cls, g_classes1[i].listing)));
    }
    UE_LOGI("class-ready-travel: totals: %zu groups before, %zu now; unlisted %zu, recalled %zu, stale %zu", g_groups1.size(),
            now.size(), unlisted, recalled, stale);
    std::wstring dead;
    const size_t deadN = class_trip_census::After(dead);
    g_phase = Phase::Done;
    coop::rig_verdict::Say(kTravelTag, stale || deadN ? Outcome::Fail : unlisted ? Outcome::Pass : Outcome::Invalid,
                           "stale=%zu unlisted=%zu recalled=%zu dead=%zu%ls", stale, unlisted, recalled, deadN, dead.c_str());
}

// In the session, at the host's world-ready: record, end the session and travel to the menu through the game mode's own
// transition (net_pump's flee: the stop, the coop teardown, mainGamemode_C::transition("/Game/menu")).
void TravelTick(coop::net::Session& session) {
    if (g_phase != Phase::Armed) return;
    if (!g_started) {
        g_started = true;
        g_startAt = ::GetTickCount64();
    }
    if (!WorldReady()) {
        if (::GetTickCount64() - g_startAt > kBoundMs) Invalid("the world was not ready within the bound");
        return;
    }
    Snapshot();
    if (g_phase == Phase::Done) return;   // the red had nothing to watch
    g_phase = Phase::ToMenu;
    g_phaseAt = ::GetTickCount64();
    UE_LOGI("class-ready-travel: the world is ready -- travelling to the menu");
    coop::net_pump::LeaveToMainMenu(session, "class_ready_drill=travel");
}

}  // namespace

void OnFrameTail() {
    if (ModeNow() != Mode::Travel || g_phase == Phase::Armed || g_phase == Phase::Done) return;
    const uint64_t now = ::GetTickCount64();
    if (g_phase == Phase::ToMenu) {
        if (WI::CurrentWorldKind() == WI::WorldKind::Other) {
            // As a second in-process load needs (the reload churn's menu leg): the cached save dropped first.
            ue_wrap::engine::ResetCachedSave();
            UE_LOGI("class-ready-travel: at the menu -- loading the save again");
            if (HANDLE t = ::CreateThread(nullptr, 0, LoadWorldThread, nullptr, 0, nullptr)) {
                ::CloseHandle(t);
                g_phase = Phase::Loading;
                g_phaseAt = now;
            } else {
                Invalid("the thread of the save load could not start");
            }
        } else if (now - g_phaseAt > kBoundMs) {
            Invalid("the travel to the menu did not arrive within the bound");
        }
        return;
    }
    if (g_load.load(std::memory_order_acquire) == 2) return Invalid("the save did not load again from the menu");
    if (WI::CurrentWorldKind() == WI::WorldKind::Gameplay && WorldReady()) return Compare();
    if (now - g_phaseAt > kBoundMs) Invalid("the second world was not ready within the bound");
}

void Tick(coop::net::Session* session) {
    const Mode mode = ModeNow();
    if (mode == Mode::Off || !session || !session->running() || session->role() != coop::net::Role::Host) return;
    if (mode == Mode::Travel) return TravelTick(*session);
    if (g_done) return;
    if (!g_started) {
        g_started = true;
        g_startAt = ::GetTickCount64();
    }
    if (!WorldReady()) {
        if (::GetTickCount64() - g_startAt > kBoundMs) Finish(mode == Mode::Unload ? kUnloadTag : kTag, Outcome::Invalid, "the world was not ready within the bound");
        return;
    }
    if (mode == Mode::Load) return Run();
    if (!g_unload.loaded) return UnloadLoad();
    UnloadWait();
}

}  // namespace coop::dev::class_ready_drill
