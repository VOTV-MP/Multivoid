// harness/autotest/autotest_switch_oillamp.cpp -- TEST-ONLY: the switch drill's oillamp arm (see autotest_switch.cpp).
//   oillamp  The host drops an oil lamp (prop_lamp_C) and fuels it; the client walks to it, fuels its own copy as the host's is
//          and presses its action 4, the lamp's own switch. The Switch family cancels the press on the copy and asks the host:
//          the copy must not change and the press must be asked once (FAIL where the copy lit on its own), and at the host's
//          reply the host's lamp must be lit, one ask granted, and the client's copy must read it lit. Red:
//          prop_switch_oil_lamp_off (client): the lamp is no switch of the family there, so its press runs on the copy.
//   Verdict: `rig: VERDICT switch-oillamp PASS|FAIL|INVALID`.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_switch_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/props/prop_act_switch.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace harness::autotest::switch_drill {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace SW = coop::prop_act_switch;
using disc_drill::OnGameThread;

namespace {

constexpr const wchar_t* kOilLamp = L"prop_lamp_C";
constexpr float kFuel = 50.f;

// The lamp's own `active`, or -1 when it does not read.
int LampOn(void* lamp) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!lamp || !R::IsLive(lamp) || !R::FindBoolProperty(R::ClassOf(lamp), L"active", off, mask) || off < 0) return -1;
    return (*(static_cast<const uint8_t*>(lamp) + off) & mask) != 0 ? 1 : 0;
}

bool Fuel(void* lamp) {
    const int32_t off = lamp ? R::FindPropertyOffset(R::ClassOf(lamp), L"fuel") : -1;
    if (off < 0) return false;
    *reinterpret_cast<float*>(static_cast<char*>(lamp) + off) = kFuel;
    return true;
}

}  // namespace

void RunOilLampHost() {
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    if (!ClientPuppetUp()) return;
    uint32_t eid = 0;
    if (!DropClass(kOilLamp, kAheadCm, 0.f, eid)) {
        Decide(kTagOilLamp, RV::Outcome::Invalid, "the oil lamp could not be dropped on the floor");
        return;
    }
    bool fueled = false;
    OnGameThread([&] { fueled = Fuel(PropOf(eid)); });
    if (!fueled) {
        Decide(kTagOilLamp, RV::Outcome::Invalid, "the oil lamp's fuel could not be written on the host");
        return;
    }
    UE_LOGI("switch-drill: HOST dropped and fueled the oil lamp eid %u", eid);
    PS::Mark("placed", std::to_string(eid));
    std::string text;
    if (!Await(kTagOilLamp, "ready", kWalkSec, text)) return;
    int was = -1;
    HostCount h0;
    OnGameThread([&] {
        was = LampOn(PropOf(eid));
        h0 = ReadHost();
    });
    PS::Mark("go");
    std::string said;
    if (!Await(kTagOilLamp, "pressed", kStepSec, said)) return;
    int host = -1;
    HostCount h1;
    OnGameThread([&] {
        host = LampOn(PropOf(eid));
        h1 = ReadHost();
    });
    const int client = std::atoi(said.c_str());
    if (was != 0 || host < 0) {
        Decide(kTagOilLamp, RV::Outcome::Invalid, "the host's oil lamp read %d before the press and %d after (wanted off, then read)",
               was, host);
        return;
    }
    if (host != 1 || h1.granted - h0.granted != 1) {
        Decide(kTagOilLamp, RV::Outcome::Fail,
               "the client's press of the oil lamp left the host's lamp %s (asks granted=%u refused=%u unlanded=%u)",
               host ? "lit" : "dark", h1.granted - h0.granted, h1.refused - h0.refused, h1.unlanded - h0.unlanded);
        return;
    }
    if (client != 1) {
        Decide(kTagOilLamp, RV::Outcome::Fail, "the host's oil lamp is lit and the client's copy reads %d", client);
        return;
    }
    Decide(kTagOilLamp, RV::Outcome::Pass,
           "the client's press of the oil lamp was cancelled on its copy and asked, lit the host's lamp once, and the copy took it");
    UE_LOGI("switch-drill: OILLAMP DONE on host");
}

void RunOilLampClient() {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!Await(kTagOilLamp, "placed", kStepSec, text)) return;
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (!WaitGT("the copy of the oil lamp", 60, [&] { return PropOf(eid) != nullptr; })) {
        PS::Mark("end", "I the copy of the oil lamp did not come");
        return;
    }
    ue_wrap::FVector at{};
    bool read = false;
    OnGameThread([&] {
        void* const p = PropOf(eid);
        read = p && E::TryGetActorLocation(p, at);
    });
    if (!read) {
        Decide(kTagOilLamp, RV::Outcome::Invalid, "the oil lamp's copy could not be placed for the walk");
        return;
    }
    if (!meet::WalkToPoint(kTagOilLamp, at, kReachCm, "oil lamp")) {
        PS::Mark("end", "I the walk to the oil lamp did not arrive");
        return;
    }
    PS::Mark("ready");
    if (!Await(kTagOilLamp, "go", kStepSec, text)) return;
    // The copy fueled as the host's is, so a press that runs here (the red) lights it; then the lamp's own action 4.
    int before = -1, after = -1;
    SW::Counts c0, c1;
    bool ran = false;
    OnGameThread([&] {
        void* const lamp = PropOf(eid);
        Fuel(lamp);
        before = LampOn(lamp);
        c0 = SW::Read();
        ran = lamp && PressAction(lamp, Press{0, 4, false, "the oil lamp's switch"});
        after = LampOn(lamp);
        c1 = SW::Read();
    });
    const uint32_t asked = c1.asked - c0.asked;
    if (!ran || before < 0 || after < 0) {
        Decide(kTagOilLamp, RV::Outcome::Invalid, "the oil lamp's action 4 could not be run on its copy (ran=%d)", ran ? 1 : 0);
        return;
    }
    if (before != after) {
        Decide(kTagOilLamp, RV::Outcome::Fail, "the press of the oil lamp ran on the client's copy (%d -> %d, asked=%u): it is cancelled "
               "here and asked", before, after, asked);
        return;
    }
    if (asked != 1) {
        Decide(kTagOilLamp, RV::Outcome::Invalid, "the oil lamp's action 4 asked the host %u times and changed nothing", asked);
        return;
    }
    if (!WaitGT("the host's reply for the oil lamp", kStepSec,
                [&] { return SW::Read().replies > c0.replies && SW::Read().lastReplyEid == eid; })) {
        PS::Mark("end", "I the host answered nothing for the oil lamp");
        return;
    }
    int now = -1;
    OnGameThread([&] { now = LampOn(PropOf(eid)); });
    PS::Mark("pressed", std::to_string(now));
    UE_LOGI("switch-drill: OILLAMP DONE on client");
}

}  // namespace harness::autotest::switch_drill
