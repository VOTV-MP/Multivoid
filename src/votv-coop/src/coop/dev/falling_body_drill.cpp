// coop/dev/falling_body_drill.cpp -- see coop/dev/falling_body_drill.h.

#include "coop/dev/falling_body_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/event_trigger.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace coop::dev::falling_body_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "fallbody";
constexpr const char* kHead    = "[FALLBODY-DRILL] ";
constexpr uint32_t kSettle     = 180;      // ticks from the host's word to slot 1's read: the birth has crossed
constexpr uint64_t kBoundMs    = 300000;   // any wait (the saucer flies in before its drop); past it, INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::falling_body_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Born, Read, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
bool g_deployed = false;   // HOST: the saucer's forceDeploy ran

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

int Count(const wchar_t* cls) {
    int n = 0;
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++n;
    return n;
}

// The saucer waits hidden for a player in its box; its forceDeploy starts the drop as that box does.
bool Deploy() {
    for (void* o : R::FindObjectsByClass(L"ufoDropper_body_C")) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"forceDeploy"));
        return f.valid() && ue_wrap::Call(o, f);
    }
    return false;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

void HostTick(coop::net::Session* s) {
    std::string rest;
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        bool fired = false;
        for (const auto& ev : coop::dev::event_trigger::Events())
            if (std::strcmp(ev.name, "fallbody_0") == 0) fired = coop::dev::event_trigger::Trigger(ev);
        if (!fired) return HostEnds(RV::Outcome::Invalid, "the eventer would not run fallbody_0");
        Next(Step::Born);
        return;
    }
    case Step::Born:
        if (!g_deployed && Deploy()) {
            g_deployed = true;
            UE_LOGI("%shost: the saucer is told to deploy", kHead);
        }
        if (Count(L"fallingBody_C") > 0) {
            UE_LOGI("%shost: the saucer's falling body stands here", kHead);
            DC::Say(W("host dropped"));
            Next(Step::Read);
        } else if (Expired()) {
            HostEnds(RV::Outcome::Invalid, g_deployed ? "the saucer never dropped its body on the host"
                                                      : "no body saucer stood on the host to deploy");
        }
        return;
    case Step::Read:
        if (DC::SeenRestOf(W("c1 bodies="), &rest))
            return HostEnds(rest != "0" ? RV::Outcome::Pass : RV::Outcome::Fail,
                            "the host's saucer dropped its body: slot 1 holds " + rest + " cop" + (rest == "1" ? "y" : "ies"));
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never reported");
        return;
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        DC::Say(W("c1 ready"));
        Next(Step::Read);
        return;
    }
    if (g_step != Step::Read || !DC::SeenHas(W("host dropped")) || ++g_ticks < kSettle) return;
    DC::Say(W("c1 bodies=") + std::to_string(Count(L"fallingBody_C")));
    Next(Step::Done);
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_ticks = 0;
    g_deployed = false;
}

}  // namespace coop::dev::falling_body_drill
