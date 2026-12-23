// coop/dev/screen_visit_drill.cpp -- see coop/dev/screen_visit_drill.h.
//
// The host judges; a client tells what it reads in a lobby-chat line. A visitor's cue and a chat line ride one ordered lane,
// so a cue the host sent before a line has been handled when the line is read: a visitor absent then never comes. A client's
// copy that stops standing before the host's leaving cue left on its own, and one that stands after it did not obey. No
// reading waits on a clock: the host's bound on each step says INVALID and names what it waited for.

#include "coop/dev/screen_visit_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/screen_visit_sync.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/keyed_objects.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <string>

namespace coop::dev::screen_visit_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace DR = coop::director;
namespace RV = coop::rig_verdict;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr const char* kVerdict = "screen_visit";
constexpr const char* kHead    = "[VISIT-DRILL] ";
constexpr const wchar_t* kTardis = L"tardis_C";
constexpr const wchar_t* kDuende = L"shitDuende_C";
constexpr FVector kSpot{1650.f, 267.f, 6098.f};  // the desk's own
constexpr float    kDelayS   = 3.f;     // for the desk's 60 s
constexpr float    kSphereCm = 1000.f;  // tardis_C's sphere
constexpr float    kReachCm  = 600.f;   // the walk's end: inside the sphere, clear of the box
constexpr int      kWalkS    = 120;     // the walk's deadline; past it, INVALID
constexpr uint64_t kTickMs   = 200;     // between two ticks: each walks the visitors' classes
constexpr uint64_t kBoundMs  = 200000;  // each of the host's waits (slot 2's join is the longest); past it, INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::screen_visit_drill) == "run";
    return on;
}

// HOST: Arm, Appear (its TARDIS appears), Live (slot 1's reading), Join (slot 2's), Enter (slot 1 walks in until the TARDIS
// leaves), Gone (both clients' copies destroyed), Done. CLIENT: Arm, Read (the visitors), Watch (its TARDIS until destroyed),
// Done.
enum class Step : uint8_t { Arm, Appear, Live, Join, Enter, Gone, Read, Watch, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
std::string g_said;         // HOST: the legs' readings
bool g_toldSlot2 = false;   // HOST: the line behind slot 2's join cues is said
uint32_t g_leaveCues0 = 0;  // CLIENT: the host's leaving cues before this run's
std::shared_ptr<DR::BackgroundWalk> g_walk;  // slot 1: the walk into the sphere
uint64_t g_refused0 = 0;    // slot 1: its own sphere's refusals as the walk began
bool g_held = false;        // slot 1: one of them came since, while its TARDIS stood

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
std::string W(const std::string& s) { return kHead + s; }

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

bool ReadBool(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(obj), name, off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
}

void* First(const wchar_t* cls) {
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) return o;
    return nullptr;
}

// The TARDIS: 1 appeared, 0 not yet or leaving, - none. The Duende: 1 seated, 0 fading, - none.
std::string Tardis() {
    void* const t = First(kTardis);
    return !t ? "-" : ReadBool(t, L"appeared") ? "1" : "0";
}
std::string Looks() {
    void* const d = First(kDuende);
    return Tardis() + " " + (!d ? "-" : ReadBool(d, L"afdsfdgdgd") ? "0" : "1");
}

void* Mint(const wchar_t* cls, const FVector& at, const FRotator& rot, float delay) {
    namespace CR = ue_wrap::class_resolve;
    const CR::Resolved r = CR::ResolveClass(cls, CR::AnyFamily(), CR::Load::Immediate);
    void* const a = r.state == CR::ClassState::Found && r.cls ? E::BeginDeferredSpawn(r.cls, at, rot) : nullptr;
    if (!a) return nullptr;
    const int32_t off = delay > 0.f ? R::FindPropertyOffset(r.cls, L"delay") : -1;
    if (off >= 0) std::memcpy(static_cast<uint8_t*>(a) + off, &delay, sizeof(delay));
    return E::FinishDeferredSpawn(a, at, rot) ? a : nullptr;
}

// The TARDIS's sphere takes no overlap while `on` is false, so nothing sends it off before slot 2 has read it.
bool SphereTakes(void* tardis, bool on) {
    static R::InstanceOffset s_sphere(L"Sphere");
    const int32_t off = s_sphere.Of(tardis);
    void* const c = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(tardis) + off) : nullptr;
    ue_wrap::ParamFrame f(c && R::IsLive(c) ? R::FindDispatchFunctionCached(R::ClassOf(c), L"SetGenerateOverlapEvents") : nullptr);
    return f.valid() && f.Set<bool>(L"bInGenerateOverlapEvents", on) && ue_wrap::Call(c, f);
}

// A leg's reading joins the verdict's text; a wrong one ends the run FAIL there.
bool Leg(const std::string& name, const std::string& got, bool ok) {
    g_said += name + " " + got + (ok ? "; " : " WRONG; ");
    if (!ok) HostEnds(RV::Outcome::Fail, g_said);
    return ok;
}

// What the host waits for in its step, for the INVALID of a passed bound.
std::string Awaited() {
    const std::string held = DC::SeenHas(W("c1 held")) ? " (slot 1's sphere was refused)" : " (no refusal from slot 1 yet)";
    std::string rest;
    switch (g_step) {
    case Step::Arm:    return "the settled world, slot 1's world and its 'c1 ready'";
    case Step::Appear: return "the host's TARDIS to appear";
    case Step::Live:   return "slot 1's reading of the visitors";
    case Step::Join:   return "slot 2's world and its reading at the join";
    case Step::Enter:  return "the host's TARDIS to leave, slot 1 walking into it" + held;
    case Step::Gone:
        return std::string("the copy to be destroyed on ") + (DC::SeenRestOf(W("c1 gone="), &rest) ? "slot 2" : "slot 1") + held;
    default:           return "nothing";
    }
}

// A client's own finding ends the run: `bad` a FAIL, `void` an INVALID.
bool ClientEnded() {
    for (const char* who : {"c1", "c2"}) {
        std::string why;
        if (DC::SeenRestOf(W(std::string(who) + " bad="), &why)) {
            HostEnds(RV::Outcome::Fail, g_said + who + ": " + why);
            return true;
        }
        if (DC::SeenRestOf(W(std::string(who) + " void="), &why)) {
            HostEnds(RV::Outcome::Invalid, g_said + who + ": " + why);
            return true;
        }
    }
    return false;
}

void HostTick(coop::net::Session* s) {
    if (ClientEnded()) return;
    if (InStep() > kBoundMs) return HostEnds(RV::Outcome::Invalid, g_said + "the bound passed waiting for " + Awaited());
    std::string rest, rest2;
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        if (s->IsSlotWorldReady(2)) return HostEnds(RV::Outcome::Invalid, "slot 2 was in before the visitors");
        if (First(kTardis) || First(kDuende)) return HostEnds(RV::Outcome::Invalid, "the save has a visitor of its own");
        void* const toilet = ue_wrap::keyed_objects::Resolve(L"basebathroomtoilet1");
        FVector at{};
        FRotator rot{};
        if (!toilet || !E::TryGetActorLocation(toilet, at) || !E::TryGetActorRotation(toilet, rot))
            return HostEnds(RV::Outcome::Invalid, "the base has no toilet");
        void* const t = Mint(kTardis, kSpot, FRotator{0.f, 35.01f, 0.f}, kDelayS);
        if (!t || !SphereTakes(t, false) || !Mint(kDuende, at, rot, 0.f))
            return HostEnds(RV::Outcome::Invalid, "a visitor could not be minted");
        Next(Step::Appear);
        return;
    }
    case Step::Appear:
        if (Tardis() != "1") return;
        DC::Say(W("host shown"));
        Next(Step::Live);
        return;
    case Step::Live:
        if (!DC::SeenRestOf(W("c1 live="), &rest)) return;
        if (Looks() != "1 1") return HostEnds(RV::Outcome::Invalid, g_said + "the host's own stand as " + Looks());
        if (!Leg("live, slot 1", rest, rest == "1 1")) return;
        if (s->IsSlotWorldReady(2)) return HostEnds(RV::Outcome::Invalid, g_said + "slot 2 joined before slot 1's reading");
        Next(Step::Join);
        return;
    case Step::Join:
        // Slot 2's join cues went out in the call that marked its world ready, so this line follows them.
        if (!g_toldSlot2 && s->IsSlotWorldReady(2)) {
            DC::Say(W("host sent"));
            g_toldSlot2 = true;
        }
        if (!DC::SeenRestOf(W("c2 join="), &rest)) return;
        if (Looks() != "1 1") return HostEnds(RV::Outcome::Invalid, g_said + "the host's own stand as " + Looks() + " at the join");
        if (!Leg("join, slot 2", rest, rest == "1 1")) return;
        if (!SphereTakes(First(kTardis), true)) return HostEnds(RV::Outcome::Invalid, g_said + "the sphere could not be opened");
        DC::Say(W("host open"));
        Next(Step::Enter);
        return;
    case Step::Enter:
        if (Tardis() != "1") Next(Step::Gone);
        return;
    case Step::Gone:
        if (!DC::SeenRestOf(W("c1 gone="), &rest) || !DC::SeenRestOf(W("c2 gone="), &rest2)) return;
        g_said += "left, slot 1 " + rest + "; left, slot 2 " + rest2;
        return HostEnds(RV::Outcome::Pass, g_said);
    default:
        return;
    }
}

// CLIENT: its part is over, and the host is told how.
void ClientEnds(const std::string& line) {
    UE_LOGI("%sclient: %s", kHead, line.c_str());
    DC::Say(W(line));
    if (g_walk && g_walk->state.load() == 0) DR::CancelBackgroundWalk(*g_walk);
    Next(Step::Done);
}

bool InSphere() {
    void* const me = coop::players::Registry::Get().Local();
    FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const float dx = at.X - kSpot.X, dy = at.Y - kSpot.Y, dz = at.Z - kSpot.Z;
    return dx * dx + dy * dy + dz * dz < kSphereCm * kSphereCm;
}

// CLIENT: its TARDIS from the reading until it is destroyed. It stops standing at the host's word and not before. Slot 1
// walks in on the way, and its own sphere must have been refused while the TARDIS stood.
void Watch(uint8_t me) {
    const std::string who = me == 1 ? "c1" : "c2";
    const std::string t = Tardis();
    const bool word = coop::screen_visit_sync::LeaveCues() > g_leaveCues0;
    if (!word && t != "1") return ClientEnds(who + " bad=its TARDIS left before the host's word");
    if (word && t == "1") return ClientEnds(who + " bad=its TARDIS stood on after the host's word");
    if (me == 1) {
        if (!g_walk && DC::SeenHas(W("host open"))) {
            g_refused0 = coop::spawn_authority::RefusalCount("tardis.sphere");
            g_walk = DR::StartBackgroundWalk(kSpot, kReachCm, kWalkS);
        }
        const uint64_t refused = coop::spawn_authority::RefusalCount("tardis.sphere");
        if (g_walk && !g_held && t == "1" && refused > g_refused0) {
            g_held = true;
            DC::Say(W("c1 held"));
        }
        if (!g_held && word)
            return ClientEnds(InSphere() ? "c1 bad=the host's TARDIS left and this machine's own sphere was never refused"
                                         : "c1 void=the TARDIS was sent off before slot 1 was in");
        if (!g_held && g_walk && g_walk->state.load() == 2)
            return ClientEnds(std::string("c1 void=no walk into the sphere: ") + g_walk->goal.failReason);
    }
    if (!word || t != "-") return;
    ClientEnds(who + " gone=at the host's word" +
               (me == 1 ? ", own sphere refused " + std::to_string(coop::spawn_authority::RefusalCount("tardis.sphere"))
                        : std::string()));
}

void ClientTick(uint8_t me) {
    if (!coop::players::Registry::Get().Local()) return;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        g_leaveCues0 = coop::screen_visit_sync::LeaveCues();
        Next(me == 1 || me == 2 ? Step::Read : Step::Done);
        return;
    case Step::Read: {
        // Read when both stand here, or when the host's line behind their cues is in: then neither is still to come.
        const std::string looks = Looks();
        if (looks != "1 1" && !DC::SeenHas(W(me == 1 ? "host shown" : "host sent"))) return;
        DC::Say(W(me == 1 ? "c1 live=" : "c2 join=") + looks);
        Next(looks == "1 1" ? Step::Watch : Step::Done);
        return;
    }
    case Step::Watch:
        return Watch(me);
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    static uint64_t s_next = 0;
    if (::GetTickCount64() < s_next) return;
    s_next = ::GetTickCount64() + kTickMs;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (!On()) return;
    if (g_walk && g_walk->state.load() == 0) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    Next(Step::Arm);
    g_stepMs = 0;
    g_toldSlot2 = g_held = false;
    g_refused0 = 0;
    g_said.clear();
}

}  // namespace coop::dev::screen_visit_drill
