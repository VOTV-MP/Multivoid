// harness/autotest/autotest_wire_parts_drill.cpp -- TEST-ONLY: a wire piston, motor, gun and teleport beam reach every
// player (coop/props/wire_sync, the parts it shows and the beam's teleport; coop/creatures/npc_world_enum, the gun's
// shots). Armed by wire_parts_drill on the host and client 1 (VOTVCOOP_CAN_DIR), three players; client 2 also for the join
// arm. The host drops the arm's props in front of itself by the game's own spawn and wires them by the wire tool's own
// calls; client 1 walks to it with the director. One arm per mechanism, each with its red (the rows' help names them):
//   parts  the host powers a piston and a motor: client 1's copies run (`active`) and the piston slides out.
//   gun    the host powers a wire gun: its shot is a world actor client 1 holds a mirror of.
//   beam   client 1 walks onto a beam the host then powers: the host orders it to the far beam, where it stands.
//   join   client 2 joins after the host powered a piston: its copy runs.
// Helpers, the prelude and the thread here; the host's half in autotest_wire_parts_drill_host.cpp, the clients' in
// _client.cpp. The markers and the wire draw are the wire drill's.

#include "harness/autotest.h"
#include "harness/autotest/drill_threads.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_switch_detail.h"   // the switch drill's drop and puppet wait, shared
#include "autotest_wire_parts_drill_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/player/players_registry.h"
#include "coop/props/wire_sync.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <windows.h>

#include <cstdio>
#include <string>

namespace harness::autotest::wire_parts_drill {

namespace R  = ue_wrap::reflection;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace WS = coop::wire_sync;
namespace WD = wire_drill;
using disc_drill::OnGameThread;

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::wire_parts_drill);
        return v == "parts" ? Arm::Parts : v == "gun" ? Arm::Gun : v == "beam" ? Arm::Beam : v == "join" ? Arm::Join : Arm::Off;
    }();
    return arm;
}

const char* TagOf(Arm a) {
    switch (a) {
    case Arm::Parts: return "wire-parts-parts";
    case Arm::Gun:   return "wire-parts-gun";
    case Arm::Beam:  return "wire-parts-beam";
    case Arm::Join:  return "wire-parts-join";
    case Arm::Off:   break;
    }
    return "wire-parts";
}

std::string FixtureText(const Fixture& f) {
    char t[128];
    std::snprintf(t, sizeof(t), "%u %u %u %u %u %u", f.battery, f.piston, f.motor, f.gun, f.beamA, f.beamB);
    return t;
}

bool ParseFixture(const std::string& t, Fixture& f) {
    return sscanf_s(t.c_str(), "%u %u %u %u %u %u", &f.battery, &f.piston, &f.motor, &f.gun, &f.beamA, &f.beamB) == 6;
}

Fixture Wanted(Arm a) {
    Fixture w;
    w.battery = a == Arm::Parts || a == Arm::Gun || a == Arm::Beam || a == Arm::Join;
    w.piston = a == Arm::Parts || a == Arm::Join;
    w.motor = a == Arm::Parts;
    w.gun = a == Arm::Gun;
    w.beamA = w.beamB = a == Arm::Beam;
    return w;
}

int BoolField(void* o, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !R::IsLive(o) || !R::FindBoolProperty(R::ClassOf(o), name, off, mask) || off < 0) return -1;
    return (*(static_cast<uint8_t*>(o) + off) & mask) != 0 ? 1 : 0;
}

float FloatField(void* o, const wchar_t* name) {
    const int32_t off = o && R::IsLive(o) ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? *reinterpret_cast<const float*>(static_cast<const char*>(o) + off) : -1.f;
}

int ShotsHere() {
    int n = 0;
    for (const wchar_t* cls : kShots)
        for (void* o : R::FindObjectsByClass(cls))
            if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++n;
    return n;
}

bool AwaitTicks(const char* tag, uint32_t n) {
    uint32_t t0 = 0;
    OnGameThread([&] { t0 = WS::Read().ticks; });
    if (WaitGT("this peer's wire lane ticks", 30, [&] { return WS::Read().ticks >= t0 + n; }, false)) return true;
    WD::Decide(tag, RV::Outcome::Invalid, "this peer's wire lane did not tick %u times", n);
    return false;
}

bool HostStart(const char* tag, Fixture& f) {
    if (!disc_drill::HostWorldUp()) return false;
    if (!PS::Await("client_ready", 480)) return false;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return false;
    if (!PS::Await("client_near", kWalkSec)) return false;
    if (!switch_drill::ClientPuppetUp()) return false;
    const Fixture w = Wanted(CurrentArm());
    struct Drop { uint32_t want; const wchar_t* cls; uint32_t* eid; float ahead, side; };
    const Drop drops[] = {{w.battery, kBattery, &f.battery, kAheadCm, -kApartCm * 1.5f},
                          {w.piston, kPiston, &f.piston, kAheadCm, -kApartCm * 0.5f},
                          {w.motor, kMotor, &f.motor, kAheadCm, kApartCm * 0.5f},
                          {w.gun, kGun, &f.gun, kAheadCm, kApartCm * 0.5f},
                          {w.beamA, kBeam, &f.beamA, kAheadCm, kApartCm * 0.5f}};
    for (const Drop& d : drops)
        if (d.want && !switch_drill::DropClass(d.cls, d.ahead, d.side, *d.eid)) {
            WD::Decide(tag, RV::Outcome::Invalid, "a %ls could not be dropped on the floor", d.cls);
            return false;
        }
    // The far beam where the floor is: a few places at least kFarBeamCm from the first beam.
    const float spots[][2] = {{kAheadCm, kApartCm * 0.5f - kFarBeamCm}, {kAheadCm, kApartCm * 0.5f + kFarBeamCm},
                            {kAheadCm + kFarBeamCm, kApartCm * 0.5f}, {kAheadCm - kFarBeamCm, kApartCm * 0.5f}};
    bool farDropped = !w.beamB;
    for (const auto& at : spots)
        if (!farDropped) farDropped = switch_drill::DropClass(kBeam, at[0], at[1], f.beamB);
    if (!farDropped) {
        WD::Decide(tag, RV::Outcome::Invalid, "the far beam could not be dropped on the floor");
        return false;
    }
    UE_LOGI("wire-parts-drill: HOST dropped the fixture, eids %s", FixtureText(f).c_str());
    PS::Mark("placed", FixtureText(f));
    std::string text;
    return WD::Await(tag, "copies", kStepSec, text);
}

bool ClientStart(const char* tag, Fixture& f) {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return false;
    PS::Mark("client_ready");
    if (!meet::WalkToHost(tag, 200.f)) return false;
    PS::Mark("client_near");
    std::string text;
    if (!WD::Await(tag, "placed", kStepSec, text)) return false;
    if (!ParseFixture(text, f)) {
        WD::Decide(tag, RV::Outcome::Invalid, "the host's placed text '%s' does not parse", text.c_str());
        return false;
    }
    if (!WaitGT("the copies of the fixture", 60, [&] {
            for (const uint32_t e : {f.battery, f.piston, f.motor, f.gun, f.beamA, f.beamB})
                if (e && !WD::PropOf(e)) return false;
            return true;
        }, false)) {
        WD::Decide(tag, RV::Outcome::Invalid, "the copies of the fixture did not come");
        return false;
    }
    PS::Mark("copies");
    return true;
}

}  // namespace harness::autotest::wire_parts_drill

namespace harness::autotest {

DWORD WINAPI WirePartsDrillThread(LPVOID /*arg*/) {
    namespace D = wire_parts_drill;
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
