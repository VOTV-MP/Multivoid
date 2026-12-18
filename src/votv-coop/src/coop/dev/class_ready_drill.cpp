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
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::class_ready_drill {
namespace {

namespace OI = ue_wrap::object_index;
namespace CR = ue_wrap::class_resolve;
namespace RDY = ue_wrap::class_ready;
using coop::rig_verdict::Outcome;

constexpr const char* kTag = "classready";
constexpr uint64_t    kBoundMs = 300000;   // a world that never readies says INVALID after this; never a pass or a fail
constexpr size_t      kCandidates = 4;     // unloaded classes tried, in registry order, until one loads

bool On() {
    static const bool on = ::coop::config::ResolveEnum(::coop::config_registry::rows::class_ready_drill) == "load";
    return on;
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

}  // namespace

void Tick(coop::net::Session* session) {
    if (!On() || g_done || !session || !session->running() || session->role() != coop::net::Role::Host) return;
    if (!g_started) {
        g_started = true;
        g_startAt = ::GetTickCount64();
    }
    if (!coop::players::Registry::Get().Local() || OI::Backlog() != 0) {
        if (::GetTickCount64() - g_startAt > kBoundMs) Finish(Outcome::Invalid, "the world was not ready within the bound");
        return;
    }
    Run();
}

}  // namespace coop::dev::class_ready_drill
