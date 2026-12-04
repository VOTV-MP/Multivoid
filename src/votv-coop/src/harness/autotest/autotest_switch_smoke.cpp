// harness/autotest/autotest_switch_smoke.cpp -- TEST-ONLY: the switch drill's smoke arm (see autotest_switch.cpp).
// The smoke detector sounds on the host's own fire check; a client may only ask it silenced. The host drops a detector
// and the client walks to it with the director. Legs in order, each ended by an event, a bound passing being INVALID:
//   1 sound   The host sounds its detector through its own `alarm(true)`; the client's copy must read it on.
//   2 check   The client's own once-a-second `check` is cancelled on its copy: the family's count must rise (the first is said).
//   3 silence The client presses silence through the prop's own verb (action 5): asked, the host turns its detector off
//           and the client's copy follows, judged when the host's marker behind its state lands.
//   4 forged  A raw PropActRequest that sounds it, forged by the client: refused as off-only and the client told, the host's
//           detector staying off. Red: switch_offonly_off (the host sounds it): FAIL there.
//   5 quiet   A silence press on the quiet detector: granted and answered with the host's state, no refusal counted. PASS when this answer lands.
//   Verdict: `rig: VERDICT switch-smoke PASS|FAIL|INVALID`.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_switch_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_switch.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstdlib>
#include <string>

namespace harness::autotest::switch_drill {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace SW = coop::prop_act_switch;
namespace RQ = coop::prop_act_request;
namespace DM = coop::dev::drill_marker;
using disc_drill::OnGameThread;

namespace {

constexpr const wchar_t* kDetector = L"prop_smokeDetec_C";
constexpr uint32_t kSilenceMarker = 1;  // the host's marker after its silence
constexpr uint8_t kSilenceAction = 5;  // the detector's action menu number that switches it

// The detector's `isActive`; false in `ok` when it does not read.
struct Siren {
    bool ok = false;
    bool on = false;
};
Siren ReadSiren(void* det) {
    Siren s;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!det || !R::FindBoolProperty(R::ClassOf(det), L"isActive", off, mask) || off < 0) return s;
    s.ok = true;
    s.on = (*(static_cast<uint8_t*>(det) + off) & mask) != 0;
    return s;
}

// The host's sounding by the game's own `alarm`, the call its fire check makes.
bool Sound(void* det, bool on) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(det), L"alarm"));
    if (!f.valid()) return false;
    f.Set<bool>(L"activate", on);
    return ue_wrap::Call(det, f);
}

// The client's silence press, as the use key ends it: the prop's own action.
bool PressSilence(void* det) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(det), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<uint8_t>(L"action", kSilenceAction);
    return ue_wrap::Call(det, f);
}

}  // namespace

void RunSmokeHost() {
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    if (!PS::Await("client_near", kStepSec)) return;
    if (!ClientPuppetUp()) return;
    uint32_t eid = 0;
    if (!DropClass(kDetector, kAheadCm, 0.f, eid)) {
        Decide(kTagSmoke, RV::Outcome::Invalid, "the smoke detector could not be dropped on the floor");
        return;
    }
    UE_LOGI("switch-drill: HOST dropped the smoke detector eid %u", eid);
    PS::Mark("placed", std::to_string(eid));
    std::string text;
    if (!Await(kTagSmoke, "copy", kStepSec, text)) return;

    // 1 sound
    bool sounded = false;
    OnGameThread([&] { sounded = Sound(PropOf(eid), true) && ReadSiren(PropOf(eid)).on; });
    if (!sounded) {
        Decide(kTagSmoke, RV::Outcome::Invalid, "the host's detector could not be sounded by its own alarm");
        return;
    }
    PS::Mark("sounding");
    // 3 silence: the client's press, asked and taken; the count is read before the client may press
    if (!Await(kTagSmoke, "ready-silence", kStepSec, text)) return;
    HostCount c0;
    OnGameThread([&] { c0 = ReadHost(); });
    PS::Mark("silence-go");
    if (!WaitGT("the host's judgement of the silence press", kStepSec, [&] {
            const HostCount h = ReadHost();
            return h.granted + h.refused > c0.granted + c0.refused;
        }))
        return;
    Siren host;
    HostCount c1;
    OnGameThread([&] {
        host = ReadSiren(PropOf(eid));
        c1 = ReadHost();
    });
    if (!host.ok || host.on || c1.granted - c0.granted != 1) {
        Decide(kTagSmoke, RV::Outcome::Fail, "the client's silence press left the host's detector %s (granted %u, refused %u; wanted off, 1, 0)",
               host.ok ? (host.on ? "sounding" : "quiet") : "unread", c1.granted - c0.granted, c1.refused - c0.refused);
        return;
    }
    UE_LOGI("switch-drill: HOST its detector was silenced by the client's press");
    // The marker follows the silence's state on the one ordered stream: its landing is the point the client judges its copy at.
    bool marked = false;
    OnGameThread([&] { marked = DM::Send(harness::session_runtime::Session(), DM::Tag::kSwitchSmoke, kSilenceMarker); });
    if (!marked) {
        Decide(kTagSmoke, RV::Outcome::Invalid, "the host's marker after the silence could not be sent");
        return;
    }
    PS::Mark("silenced");
    // 4 forged: the ask to sound it
    if (!Await(kTagSmoke, "forged", kStepSec, text)) return;
    if (!WaitGT("the host's judgement of the forged ask", kStepSec, [&] {
            const HostCount h = ReadHost();
            return h.granted + h.refused > c1.granted + c1.refused;
        }))
        return;
    HostCount c2;
    OnGameThread([&] {
        host = ReadSiren(PropOf(eid));
        c2 = ReadHost();
    });
    if (host.on || c2.granted > c1.granted) {
        Decide(kTagSmoke, RV::Outcome::Fail, "a client's forged ask sounded the host's detector (sounding=%d, granted %u)", host.on ? 1 : 0, c2.granted - c1.granted);
        return;
    }
    if (c2.refused - c1.refused != 1) {
        Decide(kTagSmoke, RV::Outcome::Fail, "the forged ask was refused %u times (wanted once)", c2.refused - c1.refused);
        return;
    }
    PS::Mark("forgedOk");
    // 5 quiet: a silence on the quiet detector is granted and answered with the host's state, and not refused
    if (!Await(kTagSmoke, "quiet", kStepSec, text)) return;
    HostCount c3;
    OnGameThread([&] {
        host = ReadSiren(PropOf(eid));
        c3 = ReadHost();
    });
    if (host.on || c3.refused != c2.refused || c3.granted - c2.granted != 1 || c3.resent - c2.resent != 1) {
        Decide(kTagSmoke, RV::Outcome::Fail, "the silence on a quiet detector was refused %u times, granted %u times and answered with the host's state %u times, the host reads %s (wanted 0, 1, 1, quiet)",
               c3.refused - c2.refused, c3.granted - c2.granted, c3.resent - c2.resent, host.on ? "sounding" : "quiet");
        return;
    }
    Decide(kTagSmoke, RV::Outcome::Pass, "the detector sounded for the client, its own check was cancelled, its silence turned it off on every peer, a forged sounding was refused, and a silence on the quiet detector was granted, answered with the host's state and not refused");
    UE_LOGI("switch-drill: SMOKE DONE on host");
}

void RunSmokeClient() {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return;
    PS::Mark("client_ready");
    if (!meet::WalkToHost(kTagSmoke, 300.f)) return;
    PS::Mark("client_near");
    std::string text;
    if (!Await(kTagSmoke, "placed", kStepSec, text)) return;
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (!WaitGT("the copy of the detector", 60, [&] { return PropOf(eid) != nullptr; })) {
        PS::Mark("end", "I the copy of the detector did not come");
        return;
    }
    ue_wrap::FVector at{};
    bool read = false;
    OnGameThread([&] {
        void* const p = PropOf(eid);
        read = p && E::TryGetActorLocation(p, at);
    });
    if (!read) {
        Decide(kTagSmoke, RV::Outcome::Invalid, "the detector's copy could not be placed for the walk");
        return;
    }
    if (!meet::WalkToPoint(kTagSmoke, at, kReachCm, "the smoke detector")) {
        PS::Mark("end", "I the walk to the detector did not arrive");
        return;
    }
    SW::Counts c0;
    OnGameThread([&] { c0 = SW::Read(); });
    PS::Mark("copy");

    // 1 sound: the copy reads the host's
    if (!Await(kTagSmoke, "sounding", kStepSec, text)) return;
    if (!WaitGT("the host's alarm on the client's copy", kStepSec, [&] { return ReadSiren(PropOf(eid)).on; })) return;
    // 2 check: the copy's own fire check is cancelled and counted
    if (!WaitGT("the copy's own check cancelled", kStepSec, [&] { return SW::Read().checkCancelled > c0.checkCancelled; })) return;
    UE_LOGI("switch-drill: CLIENT its detector's own check was cancelled %u times", SW::Read().checkCancelled);
    // 3 silence: the press, asked of the host
    PS::Mark("ready-silence");
    if (!Await(kTagSmoke, "silence-go", kStepSec, text)) return;
    SW::Counts c1;
    bool pressed = false;
    OnGameThread([&] {
        c1 = SW::Read();
        pressed = PressSilence(PropOf(eid));
    });
    SW::Counts c1b;
    OnGameThread([&] { c1b = SW::Read(); });
    if (!pressed || c1b.asked - c1.asked != 1) {
        Decide(kTagSmoke, RV::Outcome::Invalid, "the silence press could not be asked (ran=%d, asked %u)", pressed ? 1 : 0, c1b.asked - c1.asked);
        return;
    }
    if (!Await(kTagSmoke, "silenced", kStepSec, text)) return;
    // The host's marker follows its state of the silence: its landing is the event, and the copy is judged at it.
    if (!WaitGT("the host's marker after the silence on the client", kStepSec,
                [&] { return DM::Last(DM::Tag::kSwitchSmoke) == kSilenceMarker; })) {
        PS::Mark("end", "I the host's silence reached the host and no marker of it reached the client");
        return;
    }
    Siren copy;
    OnGameThread([&] { copy = ReadSiren(PropOf(eid)); });
    if (!copy.ok || copy.on) {
        Decide(kTagSmoke, RV::Outcome::Fail, "the host silenced its detector and its state landed, and the client's copy reads it %s",
               copy.ok ? "sounding" : "unread");
        return;
    }
    UE_LOGI("switch-drill: CLIENT its copy follows the host's silence");
    // 4 forged: a raw ask that sounds the detector, whose reply no press waits for
    uint32_t stale0 = 0;
    bool sent = false;
    OnGameThread([&] {
        stale0 = RQ::dev::LastStaleReply().count;
        sent = ForgeAsk(eid, true, kForgedId);
    });
    if (!sent) {
        Decide(kTagSmoke, RV::Outcome::Invalid, "the forged PropActRequest could not be sent");
        return;
    }
    if (!WaitGT("the host's answer to the forged ask", kStepSec, [&] {
            const RQ::dev::LastReply r = RQ::dev::LastStaleReply();
            return r.count > stale0 && r.id == kForgedId;
        })) {
        PS::Mark("end", "I the host answered nothing for the forged ask");
        return;
    }
    PS::Mark("forged");
    if (!Await(kTagSmoke, "forgedOk", kStepSec, text)) return;
    // 5 quiet: the silence on the quiet detector
    bool quiet = false;
    uint32_t replies0 = 0;
    OnGameThread([&] {
        replies0 = SW::Read().replies;
        quiet = PressSilence(PropOf(eid));
    });
    if (!quiet) {
        Decide(kTagSmoke, RV::Outcome::Invalid, "the silence press on the quiet detector could not run");
        return;
    }
    if (!WaitGT("the host's answer to the silence on the quiet detector", kStepSec, [&] { return SW::Read().replies > replies0; })) {
        PS::Mark("end", "I the host answered nothing for the silence on the quiet detector");
        return;
    }
    PS::Mark("quiet");
    UE_LOGI("switch-drill: SMOKE DONE on client");
}

}  // namespace harness::autotest::switch_drill
