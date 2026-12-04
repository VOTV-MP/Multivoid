// harness/autotest/autotest_wire_drill.cpp -- TEST-ONLY: a wire, its circuit and its parts are the host's
// (coop/props/wire_sync). Armed by wire_drill on the host and client 1 (VOTVCOOP_CAN_DIR), three players; client 2 also
// for the join arm. The host drops the arm's props (a wire battery, a bulb, a button, a switch) in front of itself by the
// game's own spawn and wires them by the wire tool's own calls; client 1 walks to it with the director and runs each verb
// as the player's own on its copies. One arm per mechanism, each with its red (the rows' help names them):
//   draw    client 1 draws battery to bulb: its copy is taken down and asked; it holds the host's wire, the bulb lit.
//   cut     client 1 cuts the host's lit wire: its copy stays until the host's cut, then the wire and the light go.
//   spark   client 1 sparks the bulb once, holds the spark on it and lets go: lit once, lit while held, dark after.
//   button  client 1 presses the button wired to the bulb: refused here, run on the host, the bulb lights.
//   switch  client 1 flips the switch: its copy stays until the host's flip, then follows it.
//   join    client 2 joins after the host lit a bulb, drew a wire and flipped a switch on: it shows all three.
//   forged  client 1 forges asks the judge must refuse, each counted by its reason; nothing runs.
// Helpers, the prelude and the thread here; the host's half in autotest_wire_drill_host.cpp, the clients' in _client.cpp.

#include "harness/autotest.h"
#include "harness/autotest/drill_threads.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_switch_detail.h"   // the switch drill's drop, puppet wait, verdict and signal helpers, shared
#include "autotest_wire_drill_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"
#include "coop/props/wire_sync.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace harness::autotest::wire_drill {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace WS = coop::wire_sync;
using disc_drill::OnGameThread;

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::wire_drill);
        return v == "draw" ? Arm::Draw : v == "cut" ? Arm::Cut : v == "spark" ? Arm::Spark : v == "button" ? Arm::Button
             : v == "switch" ? Arm::Switch : v == "join" ? Arm::Join : v == "forged" ? Arm::Forged : Arm::Off;
    }();
    return arm;
}

const char* TagOf(Arm a) {
    switch (a) {
    case Arm::Draw:   return "wire-draw";
    case Arm::Cut:    return "wire-cut";
    case Arm::Spark:  return "wire-spark";
    case Arm::Button: return "wire-button";
    case Arm::Switch: return "wire-switch";
    case Arm::Join:   return "wire-join";
    case Arm::Forged: return "wire-forged";
    case Arm::Off:    break;
    }
    return "wire";
}

std::string FixtureText(const Fixture& f) {
    char t[96];
    std::snprintf(t, sizeof(t), "%u %u %u %u", f.battery, f.bulb, f.button, f.sw);
    return t;
}

bool ParseFixture(const std::string& t, Fixture& f) {
    return sscanf_s(t.c_str(), "%u %u %u %u", &f.battery, &f.bulb, &f.button, &f.sw) == 4;
}

void* PropOf(uint32_t eid) {
    return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr;
}

float Dist3(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void* DrawWire(void* a, void* b) {
    void* const me = coop::players::Registry::Get().Local();
    void* const cls = R::FindClass(L"wire_C");
    ue_wrap::FVector la{}, lb{};
    if (!me || !cls || !a || !b || !E::TryGetActorLocation(a, la) || !E::TryGetActorLocation(b, lb)) return nullptr;
    void* const w = E::SpawnActor(cls, la);
    if (!w) return nullptr;
    ue_wrap::ParamFrame fa(R::FindDispatchFunctionCached(R::ClassOf(w), L"attach_a"));
    if (fa.valid() && ue_wrap::hit_result::Write(fa, L"hit", a, E::RootComponentOf(a), la) && fa.Set<void*>(L"player", me))
        ue_wrap::Call(w, fa);
    if (!R::IsLive(w)) return nullptr;
    ue_wrap::ParamFrame fb(R::FindDispatchFunctionCached(R::ClassOf(w), L"attach_b"));
    if (fb.valid() && ue_wrap::hit_result::Write(fb, L"hit", b, E::RootComponentOf(b), lb) && fb.Set<void*>(L"player", me))
        ue_wrap::Call(w, fb);
    return R::IsLive(w) ? w : nullptr;
}

void* WireBetween(void* a, void* b) {
    if (!a || !b) return nullptr;
    for (void* w : R::FindObjectsByClass(L"wire_C")) {
        if (!w || !R::IsLive(w) || R::NameStartsWith(R::NameOf(w), L"Default__")) continue;
        const int32_t oa = R::FindPropertyOffset(R::ClassOf(w), L"actor_a");
        const int32_t ob = R::FindPropertyOffset(R::ClassOf(w), L"actor_b");
        if (oa < 0 || ob < 0) continue;
        if (*reinterpret_cast<void**>(static_cast<char*>(w) + oa) == a && *reinterpret_cast<void**>(static_cast<char*>(w) + ob) == b)
            return w;
    }
    return nullptr;
}

bool Action(void* prop, uint8_t action) {
    ue_wrap::ParamFrame f(prop ? R::FindDispatchFunctionCached(R::ClassOf(prop), L"actionOptionIndex") : nullptr);
    if (!f.valid()) return false;
    f.Set<void*>(L"player", coop::players::Registry::Get().Local());
    f.Set<uint8_t>(L"action", action);
    return ue_wrap::Call(prop, f);
}

int Active(void* sw) {
    bool on = false;
    return WS::SwitchActive(sw, on) ? (on ? 1 : 0) : -1;
}

bool SendMark(uint32_t token, int slot) {
    bool ok = false;
    OnGameThread([&] {
        coop::net::Session& s = harness::session_runtime::Session();
        ok = slot >= 0 ? DM::SendToSlot(s, slot, DM::Tag::kWire, token) : DM::Send(s, DM::Tag::kWire, token);
    });
    return ok;
}

uint32_t MarksNow() {
    uint32_t n = 0;
    OnGameThread([&] { n = DM::Count(DM::Tag::kWire); });
    return n;
}

bool AwaitMark(const char* tag, uint32_t token, uint32_t since, int seconds) {
    bool have = false, ended = false;
    std::string end;
    PS::WaitFor("the other side's marker", seconds, [&] {
        OnGameThread([&] { have = DM::Count(DM::Tag::kWire) > since && DM::Last(DM::Tag::kWire) == token; });
        ended = !have && PS::Peek("end", end);
        return have || ended;
    }, false);
    if (!have && !ended) Decide(tag, RV::Outcome::Invalid, "the marker %u never came", token);
    return have;
}

bool AwaitDrained(const char* tag) {
    if (WaitGT("the host's judgement of the client's asks", kStepSec, [] { return WS::Read().queued == 0; }, false)) return true;
    Decide(tag, RV::Outcome::Invalid, "the client's asks were still queued on the host after %d s", kStepSec);
    return false;
}

void Decide(const char* tag, RV::Outcome o, const char* fmt, ...) {
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    switch_drill::Decide(tag, o, "%s", text);
}

bool Await(const char* tag, const char* name, int seconds, std::string& text) {
    return switch_drill::Await(tag, name, seconds, text);
}

bool HostStart(const char* tag, Fixture& f, bool battery, bool bulb, bool button, bool sw) {
    if (!disc_drill::HostWorldUp()) return false;
    if (!PS::Await("client_ready", 480)) return false;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return false;
    if (!PS::Await("client_near", kWalkSec)) return false;
    if (!switch_drill::ClientPuppetUp()) return false;
    struct Drop { bool want; const wchar_t* cls; uint32_t* eid; float side; };
    const Drop drops[] = {{battery, kBattery, &f.battery, -kApartCm * 1.5f}, {bulb, kBulb, &f.bulb, -kApartCm * 0.5f},
                          {button, kButton, &f.button, kApartCm * 0.5f}, {sw, kSwitch, &f.sw, kApartCm * 1.5f}};
    for (const Drop& d : drops)
        if (d.want && !switch_drill::DropClass(d.cls, kAheadCm, d.side, *d.eid)) {
            Decide(tag, RV::Outcome::Invalid, "a %ls could not be dropped on the floor", d.cls);
            return false;
        }
    UE_LOGI("wire-drill: HOST dropped the fixture, eids %s", FixtureText(f).c_str());
    PS::Mark("placed", FixtureText(f));
    std::string text;
    return Await(tag, "copies", kStepSec, text);
}

bool ClientStart(const char* tag, Fixture& f) {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return false;
    PS::Mark("client_ready");
    if (!meet::WalkToHost(tag, 200.f)) return false;
    PS::Mark("client_near");
    std::string text;
    if (!Await(tag, "placed", kStepSec, text)) return false;
    if (!ParseFixture(text, f)) {
        Decide(tag, RV::Outcome::Invalid, "the host's placed text '%s' does not parse", text.c_str());
        return false;
    }
    if (!WaitGT("the copies of the fixture", 60, [&] {
            for (const uint32_t e : {f.battery, f.bulb, f.button, f.sw})
                if (e && !PropOf(e)) return false;
            return true;
        }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the copies of the fixture did not come");
        return false;
    }
    PS::Mark("copies");
    return true;
}

}  // namespace harness::autotest::wire_drill

namespace harness::autotest {

DWORD WINAPI WireDrillThread(LPVOID /*arg*/) {
    namespace D = wire_drill;
    const D::Arm arm = D::CurrentArm();
    if (arm == D::Arm::Off) return 0;
    coop::dev::drill_marker::Enable();
    if (!peer_signal::Begin(D::TagOf(arm))) return 0;
    if (!IsClientRole()) {
        D::RunHost(arm);
        return 0;
    }
    // Client 2 is the join arm's joiner; client 1 every arm's player.
    if (!disc_drill::ClientJoined()) return 0;
    uint8_t slot = 0;
    if (!WaitGT("this client's slot", 60, [&] {
            slot = coop::players::Registry::Get().LocalPeerId();
            return slot != 0 && slot != 0xFF;
        }, false))
        return 0;
    if (slot == 2) {
        if (arm == D::Arm::Join) D::RunJoiner();
        return 0;
    }
    D::RunClient(arm);
    return 0;
}

}  // namespace harness::autotest
