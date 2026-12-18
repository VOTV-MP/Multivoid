// coop/dev/class_ready_drill.cpp -- see coop/dev/class_ready_drill.h.
//
// The host CAUSES the event it judges. The class it waits for comes from the game's asset registry (the prop Blueprints under
// /Game/objects/, class_resolve::RegistryClassNames) and is one the object index does not list: such a class is unloaded, and
// the engine's load-class call through class_resolve (Load::Immediate, the same call the class-resolve autotest makes) is what
// loads it. The drill registers its callback with class_ready BEFORE the load, so the callback can only come from the index
// announcing the new class loaded, never from the immediate call a loaded class gets.
//
// The verdict, decided on events:
//   PASS     the callback came after the load, with the class the load returned.
//   FAIL     the load returned a loaded class and the callback did not come by the next drain (the drill drains the index
//            itself, after the load), or came with another class: "the class loaded and nobody was told".
//   INVALID  nothing was measured: the world never readied, the registry is unreachable or holds no unloaded prop class, class_ready
//            refused the entry, or none of the candidates loaded. A time bound only says this.

#include "coop/dev/class_ready_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "harness/world_boot.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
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
constexpr uint64_t    kBoundMs = 300000;   // a world that never readies says INVALID after this; never a pass or a fail
constexpr size_t      kCandidates = 4;     // unloaded classes tried, in registry order, until one loads

enum class Mode : uint8_t { Off, Load, Travel };

Mode ModeNow() {
    static const Mode mode = [] {
        const std::string v = ::coop::config::ResolveEnum(::coop::config_registry::rows::class_ready_drill);
        return v == "load" ? Mode::Load : v == "travel" ? Mode::Travel : Mode::Off;
    }();
    return mode;
}

bool     g_done = false, g_started = false;
uint64_t g_startAt = 0;

// What one candidate's entry heard: the calls of its callback, and the class of the last. Each candidate's entry has its own
// (class_ready has no remove, so a candidate skipped keeps its entry and may be called later: into its own state alone).
struct Heard {
    int   calls = 0;
    void* cls = nullptr;
};
Heard g_heard[kCandidates];

void OnLoaded(void* ctx, void* cls) {
    Heard* const h = static_cast<Heard*>(ctx);
    ++h->calls;
    h->cls = cls;
}

void Finish(Outcome o, const char* what) {
    OI::DebugSetAnnounceOff(false);
    ::coop::rig_verdict::Say(kTag, o, "%s", what);
    g_done = true;
}

// The classes of the prop catalog the object index does not list, up to kCandidates, in the registry's order.
std::vector<std::wstring> UnloadedCandidates(size_t* registrySize) {
    std::vector<std::wstring> out;
    const std::vector<std::wstring> all = CR::RegistryClassNames(L"prop_");
    *registrySize = all.size();
    for (const std::wstring& name : all) {
        if (out.size() >= kCandidates) break;
        if (!OI::ClassByName(name.c_str())) out.push_back(name);
    }
    return out;
}

// One candidate: asked for, loaded, judged. True when it decided the verdict, false when it did not load (the next is tried).
bool TryCandidate(const std::wstring& name, size_t slot, bool red) {
    const Heard& heard = g_heard[slot];
    if (!RDY::WhenLoaded(name.c_str(), &OnLoaded, &g_heard[slot])) {
        Finish(Outcome::Invalid, "class_ready refused the entry");
        return true;
    }
    if (heard.calls != 0) {
        UE_LOGW("[CLASSREADY] %ls answered at once: it was loaded after all -- skipped", name.c_str());
        return false;
    }
    OI::DebugSetAnnounceOff(red);
    const CR::Resolved r = CR::ResolveClass(name.c_str(), CR::AnyFamily(), CR::Load::Immediate);
    if (r.state != CR::ClassState::Found || !r.cls) {
        OI::DebugSetAnnounceOff(false);
        UE_LOGW("[CLASSREADY] the load of %ls answered state %d -- skipped", name.c_str(), static_cast<int>(r.state));
        return false;
    }
    OI::DrainAll();   // the next drain, whatever the load's own drains left
    char text[320];
    if (heard.calls > 0 && heard.cls == r.cls) {
        std::snprintf(text, sizeof(text), "class_ready called back with the loaded %ls (%p) after the load (%d call(s))%s",
                      name.c_str(), r.cls, heard.calls, red ? " [red arm: announce off]" : "");
        Finish(Outcome::Pass, text);
    } else if (heard.calls > 0) {
        std::snprintf(text, sizeof(text), "the callback for %ls came with %p, not the loaded class %p", name.c_str(), heard.cls,
                      r.cls);
        Finish(Outcome::Fail, text);
    } else {
        std::snprintf(text, sizeof(text), "the class %ls loaded (%p) and nobody was told: no callback by the next drain%s",
                      name.c_str(), r.cls, red ? " [red arm: announce off]" : "");
        Finish(Outcome::Fail, text);
    }
    return true;
}

void Run() {
    const bool red = ::coop::config::ResolveFlag(::coop::config_registry::rows::class_ready_announce_off);
    OI::DrainAll();   // the index holds every class the world loaded, so "not listed" means not loaded
    size_t registrySize = 0;
    const std::vector<std::wstring> candidates = UnloadedCandidates(&registrySize);
    if (registrySize == 0) { Finish(Outcome::Invalid, "the asset registry gave no prop class"); return; }
    if (candidates.empty()) { Finish(Outcome::Invalid, "every prop class of the registry is loaded already"); return; }
    for (size_t slot = 0; slot < candidates.size(); ++slot) {
        UE_LOGI("[CLASSREADY] candidate %ls (registry %zu prop classes, %zu unloaded tried) red=%d", candidates[slot].c_str(),
                registrySize, candidates.size(), red ? 1 : 0);
        if (TryCandidate(candidates[slot], slot, red)) return;
    }
    Finish(Outcome::Invalid, "none of the unloaded candidates loaded");
}

// ---- the travel arm ----------------------------------------------------------------------------------------------------------
// A measure that judges nothing: its end is `rig: VERDICT classready-travel DONE`, or INVALID when the world never readied, the
// trip to the menu never arrived, or the save never loaded again.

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

struct EntrySnap {
    std::wstring name;
    void*        cls;
    uint64_t     listing;
};
struct ClassSnap {
    void*    cls;
    uint64_t listing;
};
std::vector<EntrySnap> g_entries1;
ClassSnap              g_classes1[kWatchedCount];

// The menu's save load, off the game thread as [dev] menu_autoload's worker is (harness.cpp MenuAutoloadThread): 0 running, 1 in
// gameplay, 2 failed.
std::atomic<int> g_load{0};

DWORD WINAPI LoadWorldThread(LPVOID) {
    g_load.store(harness::world_boot::BootStorySaveBlocking() ? 1 : 2, std::memory_order_release);
    return 0;
}

const char* YN(bool b) { return b ? "y" : "n"; }
unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

std::vector<EntrySnap> ReadEntries() {
    std::vector<EntrySnap> out;
    RDY::EntryView v{};
    for (size_t i = 0; RDY::EntryAt(i, &v); ++i) out.push_back(EntrySnap{v.name, v.lastCls, v.lastListing});
    return out;
}

ClassSnap ReadClass(const wchar_t* name) {
    void* const cls = OI::ClassByName(name);
    return ClassSnap{cls, cls ? OI::ClassListingId(cls) : 0};
}

// Whether the listing `listing` of the class at `cls` is gone: a class unlisted, or listed again as a new listing, answers another
// number (object_index::ClassListingId). Nothing was held when `listing` is 0.
bool ListingGone(void* cls, uint64_t listing) { return listing != 0 && (!cls || OI::ClassListingId(cls) != listing); }

void Invalid(const char* why) {
    g_phase = Phase::Done;
    coop::rig_verdict::Say(kTravelTag, Outcome::Invalid, "%s", why);
}

bool WorldReady() { return coop::players::Registry::Get().Local() && OI::Backlog() == 0; }

// The first world-ready: what every entry and the ten classes hold now.
void Snapshot() {
    g_entries1 = ReadEntries();
    size_t called = 0;
    for (const EntrySnap& e : g_entries1) called += e.listing != 0 ? 1 : 0;
    UE_LOGI("class-ready-travel: before: %zu entries, %zu called", g_entries1.size(), called);
    for (size_t i = 0; i < kWatchedCount; ++i) {
        g_classes1[i] = ReadClass(kWatched[i]);
        UE_LOGI("class-ready-travel: before: class %ls ptr %p listing %llu", kWatched[i], g_classes1[i].cls,
                U(g_classes1[i].listing));
    }
}

// The second world-ready: one line per entry the first snapshot held, the ten classes, the totals, the verdict.
void Compare() {
    const std::vector<EntrySnap> now = ReadEntries();
    size_t unlisted = 0, recalled = 0, stale = 0;
    for (size_t i = 0; i < g_entries1.size() && i < now.size(); ++i) {
        const EntrySnap& a = g_entries1[i];
        const EntrySnap& b = now[i];
        const bool gone = ListingGone(a.cls, a.listing);
        const bool again = b.listing != a.listing;
        const bool staleNow = ListingGone(b.cls, b.listing);
        unlisted += gone ? 1 : 0;
        recalled += again ? 1 : 0;
        stale += staleNow ? 1 : 0;
        UE_LOGI("class-ready-travel: %ls listing %llu -> %llu unlisted=%s recalled=%s ptr-changed=%s stale=%s entry=%zu",
                a.name.c_str(), U(a.listing), U(b.listing), YN(gone), YN(again), YN(b.cls != a.cls), YN(staleNow), i);
    }
    for (size_t i = 0; i < kWatchedCount; ++i) {
        const ClassSnap b = ReadClass(kWatched[i]);
        UE_LOGI("class-ready-travel: class %ls ptr %p -> %p listing %llu -> %llu unlisted=%s", kWatched[i], g_classes1[i].cls, b.cls,
                U(g_classes1[i].listing), U(b.listing), YN(ListingGone(g_classes1[i].cls, g_classes1[i].listing)));
    }
    UE_LOGI("class-ready-travel: totals: %zu entries before, %zu now; unlisted %zu, called again %zu, stale %zu", g_entries1.size(),
            now.size(), unlisted, recalled, stale);
    g_phase = Phase::Done;
    UE_LOGI("rig: VERDICT %s DONE stale=%zu unlisted=%zu", kTravelTag, stale, unlisted);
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
    g_phase = Phase::ToMenu;
    g_phaseAt = ::GetTickCount64();
    UE_LOGI("class-ready-travel: the world is ready -- travelling to the menu");
    coop::net_pump::FleeToMainMenuOnDeath(session, "class_ready_drill=travel");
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
        if (::GetTickCount64() - g_startAt > kBoundMs) Finish(Outcome::Invalid, "the world was not ready within the bound");
        return;
    }
    Run();
}

}  // namespace coop::dev::class_ready_drill
