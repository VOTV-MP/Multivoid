// harness/autotest/autotest_switch_arms.cpp -- TEST-ONLY: the switch drill's toggle, level and bindquiet arms (see autotest_switch.cpp).
//   toggle     The host drops a floor lamp; the client walks to it and presses it twice in one frame. The second press asks for
//            the state past the first, so the host ends on the second (off) and was granted two asks. Red:
//            prop_switch_toggle_copy_base (client): both presses ask for on and the host ends on.
//   level      The host drops a hot plate and a desk lamp; the client forges an ask of level 9 on each. The host keeps the
//            plate's level at 4 and drops the lamp's. Red: prop_switch_level_noclamp (host): the plate keeps its 9.
//   bindquiet  A live state is held for the client's lamp copy as if it had arrived before the copy was bound, and the bind's
//            Retry writes it: the copy reads it and plays no click. Red: prop_act_bind_live (client): the click plays.
//   Verdicts: `rig: VERDICT switch-toggle|switch-level|switch-bindquiet PASS|FAIL|INVALID`.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_switch_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_act_switch.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstdlib>
#include <string>

namespace harness::autotest::switch_drill {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace E  = ue_wrap::engine;
namespace SW = coop::prop_act_switch;
namespace RQ = coop::prop_act_request;
namespace AS = coop::prop_act_state;
using disc_drill::OnGameThread;

namespace {

constexpr size_t kLamp = 1, kPlate = 4, kDesk = 0;   // the cast's floor lamp, hot plate and desk lamp

// CLIENT: the walk to the copy of cast prop `i`, so a forged ask or a press is made from within reach of it.
bool WalkTo(const char* tag, uint32_t eid, const char* what) {
    ue_wrap::FVector at{};
    bool read = false;
    OnGameThread([&] {
        void* const p = PropOf(eid);
        read = p && E::TryGetActorLocation(p, at);
    });
    if (!read) {
        Decide(tag, RV::Outcome::Invalid, "the %s's copy could not be placed for the walk", what);
        return false;
    }
    if (!meet::WalkToPoint(tag, at, kReachCm, what)) {
        PS::Mark("end", std::string("I the walk to the ") + what + " did not arrive");
        return false;
    }
    return true;
}

// The host's start of an arm: the world, the client joined and near, its puppet standing here.
bool HostStart() {
    if (!disc_drill::HostWorldUp()) return false;
    if (!PS::Await("client_ready", 480)) return false;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return false;
    if (!PS::Await("client_near", kStepSec)) return false;
    return ClientPuppetUp();
}

bool ClientStart(const char* tag) {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return false;
    PS::Mark("client_ready");
    if (!meet::WalkToHost(tag, 300.f)) return false;
    PS::Mark("client_near");
    return true;
}

}  // namespace

// ---- toggle ----

void RunToggleHost() {
    if (!HostStart()) return;
    uint32_t eid = 0;
    if (!DropAt(kLamp, kAheadCm, 0.f, eid)) {
        Decide(kTagToggle, RV::Outcome::Invalid, "the floor lamp could not be dropped on the floor");
        return;
    }
    PS::Mark("placed", std::to_string(eid));
    std::string text;
    if (!Await(kTagToggle, "copy", kStepSec, text)) return;
    Sw was;
    HostCount h0;
    OnGameThread([&] {
        was = ReadSw(SwitchedOf(eid, kLamp), kLamp);
        h0 = ReadHost();
    });
    if (!was.ok || was.on) {
        Decide(kTagToggle, RV::Outcome::Invalid, "the dropped lamp reads on=%d (wanted off)", was.on ? 1 : 0);
        return;
    }
    PS::Mark("go");
    if (!Await(kTagToggle, "pressed", kStepSec, text)) return;
    Sw host, client;
    HostCount h1;
    OnGameThread([&] {
        host = ReadSw(SwitchedOf(eid, kLamp), kLamp);
        h1 = ReadHost();
    });
    if (!host.ok || !ParseSw(text, client)) {
        Decide(kTagToggle, RV::Outcome::Invalid, "the lamp could not be read on the host or from the client's word '%s'", text.c_str());
        return;
    }
    if (host.on) {
        Decide(kTagToggle, RV::Outcome::Fail,
               "the client pressed the lamp twice and the host ended on (granted %u): the second press asked for on, so it was based on "
               "the copy and not on the first press",
               h1.granted - h0.granted);
        return;
    }
    if (h1.granted - h0.granted != 2 || h1.changes - h0.changes != 2) {
        Decide(kTagToggle, RV::Outcome::Fail, "the host was granted %u asks and told %u changes for the client's two presses (wanted 2 and 2)",
               h1.granted - h0.granted, h1.changes - h0.changes);
        return;
    }
    if (client.on) {
        Decide(kTagToggle, RV::Outcome::Fail, "the host ended off and the client's copy reads on");
        return;
    }
    Decide(kTagToggle, RV::Outcome::Pass,
           "the client's two quick presses asked on and then off, the host was granted both and ended off, and the client's copy read off");
    UE_LOGI("switch-drill: TOGGLE DONE on host");
}

void RunToggleClient() {
    if (!ClientStart(kTagToggle)) return;
    std::string text;
    if (!Await(kTagToggle, "placed", kStepSec, text)) return;
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (!WaitGT("the copy of the floor lamp", 60, [&] { return SwitchedOf(eid, kLamp) != nullptr; })) {
        PS::Mark("end", "I the copy of the lamp did not come");
        return;
    }
    if (!WalkTo(kTagToggle, eid, "floor lamp")) return;
    PS::Mark("copy");
    if (!Await(kTagToggle, "go", kStepSec, text)) return;
    // Two presses in one frame: the second is made before the first's answer can come.
    Sw before, after;
    SW::Counts c0, c1;
    bool ran1 = false, ran2 = false;
    OnGameThread([&] {
        void* const lamp = PropOf(eid);
        before = ReadSw(lamp, kLamp);
        c0 = SW::Read();
        ran1 = lamp && PressAction(lamp, kPresses[1]);
        ran2 = lamp && PressAction(lamp, kPresses[1]);
        after = ReadSw(lamp, kLamp);
        c1 = SW::Read();
    });
    if (!ran1 || !ran2 || !before.ok || !after.ok) {
        Decide(kTagToggle, RV::Outcome::Invalid, "the lamp's verb could not be run twice on its copy (ran=%d,%d)", ran1 ? 1 : 0, ran2 ? 1 : 0);
        return;
    }
    if (!(before == after) || c1.asked - c0.asked != 2) {
        Decide(kTagToggle, RV::Outcome::Invalid, "the two presses changed the copy (%d) or asked %u times (wanted unchanged and 2)",
               before == after ? 0 : 1, c1.asked - c0.asked);
        return;
    }
    // The newest ask's reply follows both states on the one ordered stream; the older ask's reply is ignored.
    if (!WaitGT("the host's reply to the second press", kStepSec,
                [&] { return SW::Read().replies > c0.replies && SW::Read().lastReplyEid == eid; })) {
        PS::Mark("end", "I the host answered nothing for the presses");
        return;
    }
    Sw now;
    OnGameThread([&] { now = ReadSw(SwitchedOf(eid, kLamp), kLamp); });
    PS::Mark("pressed", SwText(now));
    UE_LOGI("switch-drill: TOGGLE DONE on client");
}

// ---- level ----

void RunLevelHost() {
    if (!HostStart()) return;
    uint32_t plate = 0, desk = 0;
    if (!DropAt(kPlate, kAheadCm, 0.f, plate) || !DropAt(kDesk, kAheadCm, kApartCm, desk)) {
        Decide(kTagLevel, RV::Outcome::Invalid, "the hot plate or the desk lamp could not be dropped on the floor");
        return;
    }
    PS::Mark("placed", std::to_string(plate) + " " + std::to_string(desk));
    std::string text;
    if (!Await(kTagLevel, "copies", kStepSec, text)) return;
    HostCount h0;
    OnGameThread([&] { h0 = ReadHost(); });
    PS::Mark("go1");
    if (!Await(kTagLevel, "leg1", kStepSec, text)) return;
    Sw pad;
    HostCount h1;
    OnGameThread([&] {
        pad = ReadSw(SwitchedOf(plate, kPlate), kPlate);
        h1 = ReadHost();
    });
    if (!pad.ok || !pad.on || pad.level != 4) {
        Decide(kTagLevel, RV::Outcome::Fail,
               "the forged ask of level 9 left the hot plate on=%d level=%d (wanted on and level 4: the level kept to the plate's range; "
               "granted %u, refused %u)",
               pad.on ? 1 : 0, pad.level, h1.granted - h0.granted, h1.refused - h0.refused);
        return;
    }
    PS::Mark("go2");
    if (!Await(kTagLevel, "leg2", kStepSec, text)) return;
    Sw lamp;
    HostCount h2;
    OnGameThread([&] {
        lamp = ReadSw(SwitchedOf(desk, kDesk), kDesk);
        h2 = ReadHost();
    });
    if (!lamp.ok || !lamp.on || lamp.level != 0 || h2.granted - h1.granted != 1) {
        Decide(kTagLevel, RV::Outcome::Fail,
               "the forged ask of level 9 left the desk lamp on=%d level=%d, granted %u (wanted on, level 0, granted 1: a lamp has no level)",
               lamp.on ? 1 : 0, lamp.level, h2.granted - h1.granted);
        return;
    }
    Decide(kTagLevel, RV::Outcome::Pass, "a forged level of 9 was kept to 4 on the hot plate and dropped on the desk lamp, both asks granted");
    UE_LOGI("switch-drill: LEVEL DONE on host");
}

void RunLevelClient() {
    if (!ClientStart(kTagLevel)) return;
    std::string text;
    if (!Await(kTagLevel, "placed", kStepSec, text)) return;
    const std::vector<std::string> words = Words(text);
    if (words.size() != 2) {
        Decide(kTagLevel, RV::Outcome::Invalid, "the host's placed text '%s' does not parse", text.c_str());
        return;
    }
    const uint32_t plate = static_cast<uint32_t>(std::strtoul(words[0].c_str(), nullptr, 10));
    const uint32_t desk = static_cast<uint32_t>(std::strtoul(words[1].c_str(), nullptr, 10));
    if (!WaitGT("the copies of the hot plate and the desk lamp", 60,
                [&] { return SwitchedOf(plate, kPlate) != nullptr && SwitchedOf(desk, kDesk) != nullptr; })) {
        PS::Mark("end", "I the copies did not come");
        return;
    }
    if (!WalkTo(kTagLevel, plate, "hot plate")) return;
    PS::Mark("copies");
    const struct { const char* go; const char* done; uint32_t eid; uint16_t id; } legs[] = {
        {"go1", "leg1", plate, kForgedId}, {"go2", "leg2", desk, kForgedId2}};
    for (const auto& leg : legs) {
        if (!Await(kTagLevel, leg.go, kStepSec, text)) return;
        uint32_t stale0 = 0;
        bool sent = false;
        OnGameThread([&] {
            stale0 = RQ::dev::LastStaleReply().count;
            sent = ForgeAsk(leg.eid, true, leg.id, 9);
        });
        if (!sent) {
            Decide(kTagLevel, RV::Outcome::Invalid, "the forged PropActRequest could not be sent");
            return;
        }
        if (!WaitGT("the host's answer to the forged ask", kStepSec, [&] {
                const RQ::dev::LastReply r = RQ::dev::LastStaleReply();
                return r.count > stale0 && r.id == leg.id;
            })) {
            PS::Mark("end", "I the host answered nothing for the forged ask");
            return;
        }
        PS::Mark(leg.done);
    }
    UE_LOGI("switch-drill: LEVEL DONE on client");
}

// ---- bindquiet ----

void RunBindHost() {
    if (!HostStart()) return;
    uint32_t eid = 0;
    if (!DropAt(kLamp, kAheadCm, 0.f, eid)) {
        Decide(kTagBind, RV::Outcome::Invalid, "the floor lamp could not be dropped on the floor");
        return;
    }
    PS::Mark("placed", std::to_string(eid));
    std::string done;
    if (!Await(kTagBind, "bind_done", kStepSec, done)) return;
    if (done[0] == 'P')
        Decide(kTagBind, RV::Outcome::Pass, "a live state held for the client's lamp copy was written at the bind: the copy read it and played no click");
    UE_LOGI("switch-drill: BINDQUIET DONE on host");
}

void RunBindClient() {
    if (!ClientStart(kTagBind)) return;
    std::string text;
    if (!Await(kTagBind, "placed", kStepSec, text)) return;
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (!WaitGT("the copy of the floor lamp", 60, [&] { return SwitchedOf(eid, kLamp) != nullptr; })) {
        PS::Mark("end", "I the copy of the lamp did not come");
        return;
    }
    // The state a press made while the copy was unbound would have been held live; the bind's own Retry (with the eid) writes it.
    Sw before, after;
    SW::Counts c0, c1;
    bool held = false;
    OnGameThread([&] {
        void* const lamp = PropOf(eid);
        const uint8_t on[] = {1, 0};
        before = ReadSw(lamp, kLamp);
        c0 = SW::Read();
        held = lamp && AS::dev::HoldLive(eid, SW::kStateKind, on, sizeof(on));
        if (held) AS::Retry(lamp, eid);
        after = ReadSw(lamp, kLamp);
        c1 = SW::Read();
    });
    if (!held || !before.ok || before.on) {
        Decide(kTagBind, RV::Outcome::Invalid, "the live state could not be held for the lamp's copy (held=%d, copy on=%d)", held ? 1 : 0,
               before.on ? 1 : 0);
        PS::Mark("bind_done", "I");
        return;
    }
    if (!after.ok || !after.on) {
        Decide(kTagBind, RV::Outcome::Fail, "the bind's Retry did not write the held state: the lamp's copy reads on=%d", after.on ? 1 : 0);
        PS::Mark("bind_done", "F");
        return;
    }
    if (c1.clicks != c0.clicks) {
        Decide(kTagBind, RV::Outcome::Fail,
               "the held state was written at the bind as a live one and the lamp played %u click(s) for a switch it never saw pressed",
               c1.clicks - c0.clicks);
        PS::Mark("bind_done", "F");
        return;
    }
    PS::Mark("bind_done", "P");
    UE_LOGI("switch-drill: BINDQUIET DONE on client");
}

}  // namespace harness::autotest::switch_drill
