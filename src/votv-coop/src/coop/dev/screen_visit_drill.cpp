// coop/dev/screen_visit_drill.cpp -- see coop/dev/screen_visit_drill.h.

#include "coop/dev/screen_visit_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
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
#include <string>

namespace coop::dev::screen_visit_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr const char* kVerdict = "screen_visit";
constexpr const char* kHead    = "[VISIT-DRILL] ";
constexpr const wchar_t* kTardis = L"tardis_C";
constexpr const wchar_t* kDuende = L"shitDuende_C";
constexpr FVector kSpot{1650.f, 267.f, 6098.f};  // the desk's own
constexpr float    kDelayS  = 3.f;               // for the desk's 60 s
constexpr uint64_t kReadMs  = 4000;              // from a word, or slot 2's ready edge, to the reading it asks for
constexpr uint64_t kGoneMs  = 8000;              // from the host's gone to a client's reading
constexpr uint64_t kSendMs  = 4000;              // between slot 1's trips into the TARDIS
constexpr uint64_t kTickMs  = 200;               // between two ticks: each walks the visitors' classes
constexpr uint64_t kBoundMs = 200000;            // any wait (slot 2's join is the longest); past it, INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::screen_visit_drill) == "run";
    return on;
}

// HOST: Arm, Appear (the TARDIS appears), Live (slot 1's reading), Join (slot 2's), Enter (slot 1 sent in until it leaves),
// Gone (both clients' readings), Done. CLIENT: Arm, Live (slot 1) or Join (slot 2), Gone, Done.
enum class Step : uint8_t { Arm, Appear, Live, Join, Enter, Gone, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint64_t g_fromMs = 0;   // CLIENT: when the awaited word came
uint64_t g_sendMs = 0;   // HOST: slot 1's next trip
int g_sends = 0;
bool g_ok = true;        // HOST: every leg so far held
std::string g_said;      // HOST: the legs' readings

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_fromMs = 0; }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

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

void Leg(const std::string& name, bool ok, const std::string& got) {
    g_ok = g_ok && ok;
    g_said += name + " " + got + (ok ? "; " : " WRONG; ");
}

void HostTick(coop::net::Session* s) {
    if (InStep() > kBoundMs)
        return HostEnds(RV::Outcome::Invalid, g_said + "a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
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
        Leg("live, slot 1", rest == "1 1", rest);
        if (s->IsSlotWorldReady(2)) return HostEnds(RV::Outcome::Invalid, g_said + "slot 2 joined before slot 1's reading");
        Next(Step::Join);
        return;
    case Step::Join: {
        if (!DC::SeenRestOf(W("c2 join="), &rest)) return;
        if (Looks() != "1 1") return HostEnds(RV::Outcome::Invalid, g_said + "the host's own stand as " + Looks() + " at the join");
        Leg("join, slot 2", rest == "1 1", rest);
        if (!SphereTakes(First(kTardis), true)) return HostEnds(RV::Outcome::Invalid, g_said + "the sphere could not be opened");
        Next(Step::Enter);
        return;
    }
    case Step::Enter: {
        if (Tardis() == "-") {
            DC::Say(W("host gone"));
            Next(Step::Gone);
            return;
        }
        if (Tardis() != "1" || ::GetTickCount64() < g_sendMs) return;
        g_sendMs = ::GetTickCount64() + kSendMs;
        // From one side, then the other: each trip is a move into the sphere.
        const float side = (++g_sends % 2) ? 150.f : -150.f;
        if (!coop::teleport_client::OrderToPose(*s, 1, FVector{kSpot.X + side, kSpot.Y, kSpot.Z + 100.f}, FRotator{}))
            return HostEnds(RV::Outcome::Invalid, g_said + "slot 1 could not be sent to the TARDIS");
        return;
    }
    case Step::Gone:
        if (!DC::SeenRestOf(W("c1 gone="), &rest) || !DC::SeenRestOf(W("c2 gone="), &rest2)) return;
        Leg("left, slot 1", rest.rfind("- ", 0) == 0, rest);
        Leg("left, slot 2", rest2.rfind("- ", 0) == 0, rest2);
        return HostEnds(g_ok ? RV::Outcome::Pass : RV::Outcome::Fail, g_said);
    default:
        return;
    }
}

// True once `word` was seen `ms` ago.
bool Since(const char* word, uint64_t ms) {
    if (!g_fromMs && DC::SeenHas(W(word))) g_fromMs = ::GetTickCount64();
    return g_fromMs && ::GetTickCount64() - g_fromMs >= ms;
}

void ClientTick(uint8_t me) {
    if (!coop::players::Registry::Get().Local()) return;
    const std::string who = "c" + std::to_string(me);
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        Next(me == 1 ? Step::Live : me == 2 ? Step::Join : Step::Done);
        return;
    case Step::Live:
        if (!Since("host shown", kReadMs)) return;
        DC::Say(W("c1 live=") + Looks());
        Next(Step::Gone);
        return;
    case Step::Join:
        if (InStep() < 2 * kReadMs) return;
        DC::Say(W("c2 join=") + Looks());
        Next(Step::Gone);
        return;
    case Step::Gone:
        if (!Since("host gone", kGoneMs)) return;
        // With it, how often this machine's own sphere was entered and refused.
        DC::Say(W((who + " gone=").c_str()) + Tardis() + " own sphere " +
                std::to_string(coop::spawn_authority::RefusalCount("tardis.sphere")));
        Next(Step::Done);
        return;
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
    Next(Step::Arm);
    g_stepMs = g_sendMs = 0;
    g_sends = 0;
    g_ok = true;
    g_said.clear();
}

}  // namespace coop::dev::screen_visit_drill
