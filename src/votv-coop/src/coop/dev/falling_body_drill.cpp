// coop/dev/falling_body_drill.cpp -- see coop/dev/falling_body_drill.h.

#include "coop/dev/falling_body_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/event_fire_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::falling_body_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "fallbody";
constexpr const char* kHead    = "[FALLBODY-DRILL] ";
constexpr const wchar_t* kBody = L"fallingBody_C";
constexpr uint64_t kBoundMs    = 300000;   // any wait; past it, INVALID
constexpr float kFellCm        = 500.0f;   // a copy that fell less than this did not follow the host's

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::falling_body_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Deploy, Fall, Read, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;

// What this peer saw of the body: the most that stood at once, and the heights the first one passed.
struct Watch {
    int most = 0, now = 0;
    float top = 0.0f, low = 0.0f;
};
Watch g_watch;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const char* s) { return std::string(kHead) + s; }

void Look() {
    g_watch.now = 0;
    for (void* o : R::FindObjectsByClass(kBody)) {
        ue_wrap::FVector at{};
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        ++g_watch.now;
        if (g_watch.now > 1 || !ue_wrap::engine::TryGetActorLocation(o, at)) continue;
        g_watch.top = g_watch.most ? (std::max)(g_watch.top, at.Z) : at.Z;
        g_watch.low = g_watch.most ? (std::min)(g_watch.low, at.Z) : at.Z;
        g_watch.most = (std::max)(g_watch.most, 1);
    }
    g_watch.most = (std::max)(g_watch.most, g_watch.now);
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
    DC::Say(W("over"));
    Next(Step::Done);
}

void Judge(const std::string& rest) {
    int most = 0, left = 0, fell = 0;
    if (std::sscanf(rest.c_str(), "%d left=%d fell=%d", &most, &left, &fell) != 3)
        return HostEnds(RV::Outcome::Invalid, "slot 1's report does not read: " + rest);
    char why[200];
    std::snprintf(why, sizeof(why), "the host's body fell %.0f cm; slot 1 held %d at most, its copy fell %d cm, %d left after the end",
                  g_watch.top - g_watch.low, most, fell, left);
    HostEnds(most == 1 && left == 0 && fell >= static_cast<int>(kFellCm) ? RV::Outcome::Pass : RV::Outcome::Fail, why);
}

void HostTick(coop::net::Session* s) {
    std::string rest;
    switch (g_step) {
    case Step::Arm: {
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 was never ready");
            return;
        }
        namespace efs = coop::event_fire_sync;
        if (!efs::HostFire(efs::FireKind::RunEvent, L"fallbody_0", L"None"))
            return HostEnds(RV::Outcome::Invalid, "the eventer would not run fallbody_0");
        Next(Step::Deploy);
        return;
    }
    case Step::Deploy:
        if (Deploy()) {
            UE_LOGI("%shost: the saucer is told to deploy", kHead);
            Next(Step::Fall);
        } else if (Expired()) {
            HostEnds(RV::Outcome::Invalid, "no body saucer stood on the host to deploy");
        }
        return;
    case Step::Fall:
        Look();
        if (g_watch.most && !g_watch.now) {
            UE_LOGI("%shost: the saucer's body fell %.0f cm and ended", kHead, g_watch.top - g_watch.low);
            if (g_watch.top - g_watch.low < kFellCm)
                return HostEnds(RV::Outcome::Invalid, "the host's own body was not seen to fall");
            DC::Say(W("host ended"));
            Next(Step::Read);
        } else if (Expired()) {
            HostEnds(RV::Outcome::Invalid, g_watch.most ? "the host's body never ended" : "the saucer never dropped its body on the host");
        }
        return;
    case Step::Read:
        if (DC::SeenRestOf(W("c1 most="), &rest)) return Judge(rest);
        if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never reported");
        return;
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    if (DC::SeenHas(W("over"))) return Next(Step::Done);  // the host has its verdict
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        DC::Say(W("c1 ready"));
        Next(Step::Read);
        return;
    }
    if (g_step != Step::Read) return;
    Look();
    // The copy's destroy went ahead of the host's line down the same ordered lane: a copy still here never got its end.
    if (!DC::SeenHas(W("host ended"))) return;
    char said[96];
    std::snprintf(said, sizeof(said), "c1 most=%d left=%d fell=%.0f", g_watch.most, g_watch.now, g_watch.top - g_watch.low);
    UE_LOGI("%sslot 1: %s", kHead, said);
    DC::Say(W(said));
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
    g_watch = {};
}

}  // namespace coop::dev::falling_body_drill
