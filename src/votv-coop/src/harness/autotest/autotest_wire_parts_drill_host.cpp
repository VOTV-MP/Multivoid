// harness/autotest/autotest_wire_parts_drill_host.cpp -- TEST-ONLY: the wire parts drill's host (see
// autotest_wire_parts_drill.cpp). It drops and wires the fixture, waits for its own circuit's words (a part's edge on, a
// shot enrolled, a beam's teleport seen), sends its marker behind them for the client's read, and says every verdict.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_wire_parts_drill_detail.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/creatures/npc_world_enum.h"
#include "coop/element/registry.h"
#include "coop/props/wire_sync.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace harness::autotest::wire_parts_drill {

namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace WS = coop::wire_sync;
namespace WD = wire_drill;
using disc_drill::OnGameThread;

namespace {

// The host's wire from the battery to `part`, drawn as its player draws, and the part's edge on sent (0: none waited).
bool HostWire(const char* tag, uint32_t battery, uint32_t part, bool waitOn) {
    void* wire = nullptr;
    OnGameThread([&] { wire = WD::DrawWire(WD::PropOf(battery), WD::PropOf(part)); });
    if (!wire) {
        WD::Decide(tag, RV::Outcome::Invalid, "the host's wire from eid %u to eid %u did not stand", battery, part);
        return false;
    }
    if (waitOn && !WaitGT("the host's part on by its circuit", 30, [&] { return WS::PartShown(part); }, false)) {
        WD::Decide(tag, RV::Outcome::Invalid, "the host's part eid %u did not come on on its own circuit", part);
        return false;
    }
    return true;
}

// The client's report `name`: its words, read as up to three numbers.
bool Report(const char* tag, const char* name, int (&v)[3], int seconds = kStepSec) {
    std::string said;
    if (!WD::Await(tag, name, seconds, said)) return false;
    v[0] = v[1] = v[2] = -1;
    if (sscanf_s(said.c_str(), "%d %d %d", &v[0], &v[1], &v[2]) < 1) {
        WD::Decide(tag, RV::Outcome::Invalid, "the client's '%s' report '%s' does not parse", name, said.c_str());
        return false;
    }
    return true;
}

void Parts(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f)) return;
    if (!HostWire(tag, f.battery, f.piston, true) || !HostWire(tag, f.battery, f.motor, true)) return;
    // Both edges on were sent before this marker.
    WD::SendMark(kPowered);
    int got[3];
    if (!Report(tag, "got", got)) return;
    if (got[0] != 1) WD::Decide(tag, RV::Outcome::Fail, "the client's piston copy does not run while the host's is powered (active %d)", got[0]);
    else if (got[1] != 1) WD::Decide(tag, RV::Outcome::Fail, "the client's motor copy does not run while the host's is powered (active %d)", got[1]);
    else if (got[2] != 1) WD::Decide(tag, RV::Outcome::Invalid, "the client's piston ran but never slid out");
    else WD::Decide(tag, RV::Outcome::Pass, "the host's powered piston and motor ran on the client's copies, and its piston slid out");
}

void Gun(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f)) return;
    if (!HostWire(tag, f.battery, f.gun, false)) return;
    void* shot = nullptr;
    if (!WaitGT("the host's gun's shot", 60, [&] {
            for (const wchar_t* cls : kShots)
                for (void* o : R::FindObjectsByClass(cls))
                    if (!shot && o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) shot = o;
            return shot != nullptr;
        }, false)) {
        WD::Decide(tag, RV::Outcome::Invalid, "the host's powered gun fired no shot");
        return;
    }
    // The spawn catch enrolls at its drain: a shot with no element once the queue reads empty was never caught.
    EL::ElementId eid = EL::kInvalidId;
    bool alive = true;
    if (!WaitGT("the spawn catch's drain", 30, [&] {
            alive = R::IsLive(shot);
            eid = alive ? EL::Registry::Get().EidForActor(shot) : EL::kInvalidId;
            return !alive || eid != EL::kInvalidId || coop::npc_world_enum::PendingExSpawnCount() == 0;
        }, false)) {
        WD::Decide(tag, RV::Outcome::Invalid, "the host's spawn catch never drained");
        return;
    }
    if (!alive) {
        WD::Decide(tag, RV::Outcome::Invalid, "the host's shot was gone before the drain");
        return;
    }
    if (eid == EL::kInvalidId) {
        WD::Decide(tag, RV::Outcome::Fail, "the host's gun's shot has no element after the spawn catch drained: it is not mirrored");
        return;
    }
    UE_LOGI("wire-parts-drill: HOST the gun's shot is world actor eid %u", static_cast<unsigned>(eid));
    WD::SendMark(kShotSent);
    int got[3];
    if (!Report(tag, "got", got)) return;
    if (got[0] < 1) WD::Decide(tag, RV::Outcome::Fail, "the client holds no mirror of the host's shot");
    else WD::Decide(tag, RV::Outcome::Pass, "the host's gun's shot was caught as a world actor and the client holds its mirror (%d)", got[0]);
}

void Beam(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f)) return;
    // The first beam sends to the far one, as the beam's own link does.
    bool linked = false;
    OnGameThread([&] {
        void* const a = WD::PropOf(f.beamA);
        const int32_t ot = a ? R::FindPropertyOffset(R::ClassOf(a), L"tpto") : -1;
        if (ot >= 0) {
            *reinterpret_cast<void**>(static_cast<char*>(a) + ot) = WD::PropOf(f.beamB);
            linked = true;
        }
    });
    if (!linked) {
        WD::Decide(tag, RV::Outcome::Invalid, "the first beam has no tpto to link");
        return;
    }
    PS::Mark("linked");
    std::string text;
    if (!WD::Await(tag, "onbeam", kWalkSec, text)) return;
    const WS::Counts c0 = WS::Read();
    if (!HostWire(tag, f.battery, f.beamA, false)) return;
    if (!WaitGT("the beam's teleport of the client's body", 30, [&] { return WS::Read().tpSeen > c0.tpSeen; }, false)) {
        WD::Decide(tag, RV::Outcome::Invalid, "the powered beam never moved the client's body on the host");
        return;
    }
    // The order, when sent, went before this marker.
    WD::SendMark(kTpDone, 1);
    int got[3];
    if (!Report(tag, "got", got)) return;
    if (got[0] != 1) WD::Decide(tag, RV::Outcome::Fail, "the beam moved the client's body on the host, but the client stands %d cm from the far beam", got[1]);
    else WD::Decide(tag, RV::Outcome::Pass, "the host's beam moved the client's body, and the client was ordered to the far beam and stands there (%d cm)", got[1]);
}

void Join(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f)) return;
    if (!HostWire(tag, f.battery, f.piston, true)) return;
    bool early = false;
    OnGameThread([&] { early = harness::session_runtime::Session().IsSlotWorldReady(2); });
    if (early) {
        WD::Decide(tag, RV::Outcome::Invalid, "client 2's world was ready before the piston was powered");
        return;
    }
    UE_LOGI("wire-parts-drill: HOST the piston is powered; client 2 not ready yet");
    if (!WaitGT("client 2's world-ready", kJoinSec, [] { return harness::session_runtime::Session().IsSlotWorldReady(2); }, false)) {
        WD::Decide(tag, RV::Outcome::Invalid, "client 2 never reached world-ready");
        return;
    }
    // The join's replay ran at the ready edge, before this tick: the marker lands behind it.
    WD::SendMark(kJoined, 2);
    PS::Mark("placed2", FixtureText(f));
    int got[3];
    if (!Report(tag, "got2", got, kStepSec * 2)) return;
    if (got[0] != 1) WD::Decide(tag, RV::Outcome::Fail, "the joiner was not told the host's piston is on");
    else if (got[1] != 1) WD::Decide(tag, RV::Outcome::Fail, "the joiner's piston copy does not run (active %d)", got[1]);
    else WD::Decide(tag, RV::Outcome::Pass, "the joiner was told the host's piston is on, and its copy runs");
}

}  // namespace

void RunHost(Arm arm) {
    const char* const tag = TagOf(arm);
    switch (arm) {
    case Arm::Parts: Parts(tag); break;
    case Arm::Gun:   Gun(tag); break;
    case Arm::Beam:  Beam(tag); break;
    case Arm::Join:  Join(tag); break;
    case Arm::Off:   break;
    }
    UE_LOGI("wire-parts-drill: HOST %s done", tag);
}

}  // namespace harness::autotest::wire_parts_drill
