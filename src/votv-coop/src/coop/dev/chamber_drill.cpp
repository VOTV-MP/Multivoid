// coop/dev/chamber_drill.cpp -- see coop/dev/chamber_drill.h.

#include "coop/dev/chamber_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/event_box_authority.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::chamber_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "chamber";
constexpr const char* kHead    = "[CHAMBER-DRILL] ";
constexpr const wchar_t* kTrigger = L"trigger_tpChamberSpawn_C";
constexpr const wchar_t* kChamber = L"prop_teleportChamber_C";
constexpr const wchar_t* kGun     = L"prop_gravgun_C";
constexpr uint64_t kTickMs  = 200;      // between two ticks: each walks the classes above
constexpr uint64_t kBoundMs = 120000;   // a step's bound; past it, INVALID
constexpr int      kLast    = 25;       // CLIENT: ticks past the last arrival, in which a second chamber would show

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::chamber_drill) == "run";
    return on;
}

// HOST: Arm, Shown (its own run made the chamber), Report, Done. CLIENT: Arm, Go, Shown (its own run passed the
// chamber's step), Read, Done.
enum class Step : uint8_t { Arm, Go, Shown, Read, Report, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
int g_ticks = 0;
int g_guns0 = 0;            // the gravity guns here before the event
uint32_t g_refused0 = 0;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const std::string& s) { return kHead + s; }

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

void ClientEnds(const std::string& line) {
    UE_LOGI("%sclient: %s", kHead, line.c_str());
    DC::Say(W(line));
    Next(Step::Done);
}

int CountOf(const wchar_t* cls, void** first = nullptr) {
    int n = 0;
    for (void* o : R::FindObjectsByClass(cls)) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        if (first && n == 0) *first = o;
        ++n;
    }
    return n;
}

// The trigger's own run, as the event box calls it: owner the player who walked in, index 0.
bool RunTrigger() {
    void* t = nullptr;
    CountOf(kTrigger, &t);
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::ParamFrame f(t ? R::FindDispatchFunctionCached(R::ClassOf(t), L"runTrigger") : nullptr);
    return me && f.valid() && f.Set<void*>(L"owner", me) && f.Set<int32_t>(L"index", 0) && ue_wrap::Call(t, f);
}

// The show's screen flash is made in the same run right after the chamber, so a set `blur` says the chamber's step is past.
bool Shown() {
    void* t = nullptr;
    CountOf(kTrigger, &t);
    static R::InstanceOffset s_blur(L"blur");
    const int32_t off = t ? s_blur.Of(t) : -1;
    return off >= 0 && *reinterpret_cast<void**>(static_cast<uint8_t*>(t) + off) != nullptr;
}

void HostTick(coop::net::Session* s) {
    std::string rest;
    if (DC::SeenRestOf(W("c1 void="), &rest)) return HostEnds(RV::Outcome::Invalid, "slot 1: " + rest);
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready");
            return;
        }
        if (CountOf(kChamber)) return HostEnds(RV::Outcome::Invalid, "the save has a chamber already");
        g_guns0 = CountOf(kGun);
        if (!RunTrigger()) return HostEnds(RV::Outcome::Invalid, "the host's trigger could not be run");
        DC::Say(W("host go"));
        Next(Step::Shown);
        return;
    case Step::Shown:
        if (!Shown() || !CountOf(kChamber)) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the host's run made no chamber");
            return;
        }
        Next(Step::Report);
        return;
    case Step::Report: {
        if (!DC::SeenRestOf(W("c1 read="), &rest)) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never read its world");
            return;
        }
        const int chambers = CountOf(kChamber), guns = CountOf(kGun) - g_guns0;
        int c = -1, g = -1;
        unsigned refused = 0;
        if (chambers != 1 || guns != 1 || std::sscanf(rest.c_str(), "%d %d %u", &c, &g, &refused) != 3)
            return HostEnds(RV::Outcome::Invalid, "the host holds " + std::to_string(chambers) + " chamber(s) and " +
                                                      std::to_string(guns) + " gun(s); slot 1 said " + rest);
        HostEnds(c == 1 && g == 1 ? RV::Outcome::Pass : RV::Outcome::Fail,
                 "slot 1 saw the show and holds " + std::to_string(c) + " chamber(s) and " + std::to_string(g) +
                     " gravity gun(s) of the host's 1 and 1; its own refused " + std::to_string(refused));
        return;
    }
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        g_guns0 = CountOf(kGun);
        g_refused0 = coop::event_box_authority::DevChamberRefusals();
        DC::Say(W("c1 ready"));
        Next(Step::Go);
        return;
    case Step::Go:
        if (!DC::SeenHas(W("host go"))) return;
        if (!RunTrigger()) return ClientEnds("c1 void=its trigger could not be run");
        Next(Step::Shown);
        return;
    case Step::Shown:
        if (!Shown()) {
            if (Expired()) ClientEnds("c1 void=its trigger's show never ran");
            return;
        }
        Next(Step::Read);
        return;
    case Step::Read: {
        const int chambers = CountOf(kChamber), guns = CountOf(kGun) - g_guns0;
        if (chambers < 1 || guns < 1) {
            if (Expired()) ClientEnds("c1 read=" + std::to_string(chambers) + " " + std::to_string(guns) + " 0");
            return;
        }
        if (++g_ticks < kLast) return;
        ClientEnds("c1 read=" + std::to_string(chambers) + " " + std::to_string(guns) + " " +
                   std::to_string(coop::event_box_authority::DevChamberRefusals() - g_refused0));
        return;
    }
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
    if (!On() || g_step == Step::Done) return;
    Next(Step::Arm);
    g_stepMs = 0;
}

}  // namespace coop::dev::chamber_drill
