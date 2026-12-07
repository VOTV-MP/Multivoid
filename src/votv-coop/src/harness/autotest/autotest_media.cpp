// harness/autotest/autotest_media.cpp -- TEST-ONLY: a placed radio, a TV and an ATV's radio are the host's state on both peers
// (coop/world/media_device_sync). A verdict is decided by an event; a bound passing with none is INVALID. Armed by
// media_device_drill on both peers (VOTVCOOP_CAN_DIR, media_device_assets): every peer first points the game's asset folder at the
// rig's folder (the rig's media tool writes it) and refills the radio and TV lists, so each device has the same two tracks.
//   radio, tv, atv  The host places the device (atv: the world's first ATV's radio). The client opens its interface and edits
//         it as a player does (a pick, stop, play, mode; the TV: a channel, a pick, stop, play, the picture). Each edit ends
//         at the client's lane: asked of the host, or kept back by media_device_edit_off (FAIL there). The host then judges
//         what it took, and that its lane answered (FAIL where media_device_send_off kept the answer back). Last the host
//         picks another track (a TV: another channel too): its lane sends it (FAIL as above), and the client's copy, once
//         the state naming the track has come and the copy has settled, must read it, within seconds of the host's time.
//         `rig: VERDICT media-radio|media-tv|media-atv PASS|FAIL|INVALID`.
//   join  With the rig's --rejoin. The host places a radio and a TV, each with a track and stopped (so no heartbeat tells a
//         joiner), the client leaves, and at the rejoined client's ready edge (VOTVCOOP_MEDIA_DRILL_REJOIN=1) the host's lane
//         must send both again (FAIL at its first poll after the edge, with media_device_send_off) and the joiner's copies
//         must read them once they have settled: `rig: VERDICT media-join ...`.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "media_drill.h"
#include "rejoin_steps.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/media_device_sync.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/atv.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

namespace PS  = harness::autotest::peer_signal;
namespace RV  = coop::rig_verdict;
namespace MS  = coop::media_device_sync;
namespace MDR = media_drill;
namespace A   = ue_wrap::atv;
using disc_drill::OnGameThread;
using MDR::Expect;

constexpr int kStepSec = 120;
constexpr int64_t kTimeSlackTicks = 50000000;   // 5 s between the two peers' reads of one playing track

enum class Arm { Radio, Tv, Atv, Join };

Arm ArmOf() {
    const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::media_device_drill);
    return v == "tv" ? Arm::Tv : v == "atv" ? Arm::Atv : v == "join" ? Arm::Join : Arm::Radio;
}

const char* TagOf(Arm a) {
    return a == Arm::Tv ? "media-tv" : a == Arm::Atv ? "media-atv" : a == Arm::Join ? "media-join" : "media-radio";
}

MS::Counters Counters() {
    MS::Counters c;
    OnGameThread([&] { c = MS::Read(); });
    return c;
}

bool ReadDevice(const std::string& key, MDR::MD::State& s) {
    bool read = false;
    OnGameThread([&] {
        void* device = MDR::Find(key);
        read = device && MDR::MD::Read(device, s);
    });
    return read;
}

// The other peer's signal `name`, unless it said its verdict (`endName`) first. False then, and on a bound (INVALID said).
bool AwaitSignal(const char* name, const char* endName, std::string& text) {
    bool have = false;
    std::string end;
    PS::WaitFor(name, kStepSec, [&] {
        have = PS::Peek(name, text);
        return have || PS::Peek(endName, end);
    });
    return have;
}

std::string Numbered(const char* prefix, int n) { return prefix + std::to_string(n); }

// One edit of the client's hand and what the host must read once it has taken it.
struct Step {
    const char* name;
    std::function<void()> act;
    Expect expect;
};

// ---- the device arms ----

struct Device {
    std::string key;     // the lane's key for it
    uint64_t a = 0, b = 0;
    bool tv = false;
};

std::vector<Step> ClientSteps(const Device& d) {
    const std::string key = d.key;
    const uint64_t a = d.a;
    if (!d.tv)
        return {
            {"the client picks a", [=] { MDR::Pick(key, a, true); }, {MDR::kKeepChannel, a, true, 0, false}},
            {"the client stops", [] { MDR::Button(MDR::kStopButton); }, {MDR::kKeepChannel, a, false, 0, false}},
            {"the client plays", [] { MDR::Button(MDR::kPlayButton); }, {MDR::kKeepChannel, a, true, 0, false}},
            {"the client changes the mode", [] { MDR::Button(MDR::kModeButton); }, {MDR::kKeepChannel, a, true, 1, false}},
        };
    return {
        {"the client takes channel 1", [] { MDR::SetChannel(1); }, {1, 0, false, -1, false}},
        {"the client picks a", [=] { MDR::Pick(key, a, true); }, {1, a, true, -1, false}},
        {"the client stops", [] { MDR::Button(MDR::kStopButton); }, {1, a, false, -1, false}},
        {"the client plays", [] { MDR::Button(MDR::kPlayButton); }, {1, a, true, -1, false}},
        {"the client changes the picture", [=] { MDR::SetPicture(key); }, {1, a, true, -1, true}},
    };
}

// What the host must read after its own pick of b.
Expect HostPickExpect(const Device& d) {
    return d.tv ? Expect{2, d.b, true, -1, true} : Expect{MDR::kKeepChannel, d.b, true, 1, false};
}

// CLIENT: one edit. The lane decides it at its next poll: asked of the host (an edit sent) or kept back by the red.
bool ClientEdit(Arm arm, int n, const Step& step) {
    const MS::Counters c0 = Counters();
    step.act();
    if (!WaitGT("the client's lane's decision on the edit", kStepSec, [&] {
            const MS::Counters c = MS::Read();
            return c.editsSent + c.editsRefused > c0.editsSent + c0.editsRefused;
        }))
        return false;
    const MS::Counters c = Counters();
    if (c.editsSent == c0.editsSent) {
        RV::Say(TagOf(arm), RV::Outcome::Fail, "step %d (%s): the edit was never asked of the host (asked %u, kept back %u)", n, step.name,
                c.editsSent, c.editsRefused);
        PS::Mark("client_done", "F");
        return false;
    }
    UE_LOGI("media-drill: CLIENT step %d (%hs) asked of the host", n, step.name);
    PS::Mark(Numbered("c", n).c_str());
    std::string said;
    return AwaitSignal(Numbered("h", n).c_str(), "host_done", said);
}

// The host's lane's decision, after decision number `after`, to send this device holding a state that is `expect`: its answer
// to this edit, which neither a heartbeat of an older state nor another device's send can be. Game thread.
bool AnswerOf(const std::string& key, uint32_t after, const Expect& expect, MS::SentRecord& rec) {
    return MS::LastSent(std::wstring(key.begin(), key.end()), rec) && rec.number > after && MDR::Matches(rec.state, expect);
}

// HOST: the client's edit n arrived, was taken, read as it must, and answered by the host's lane.
bool HostTakes(Arm arm, int n, const Step& step, const Device& d, MS::Counters& base) {
    std::string said;
    if (!AwaitSignal(Numbered("c", n).c_str(), "client_done", said)) return false;
    if (!WaitGT("the host's lane to take the client's edit", kStepSec, [&] {
            const MS::Counters c = MS::Read();
            return c.taken > base.taken && c.pending == 0;
        }))
        return false;
    MDR::MD::State s;
    if (!ReadDevice(d.key, s) || !MDR::Matches(s, step.expect)) {
        RV::Say(TagOf(arm), RV::Outcome::Fail, "step %d (%s): the host took the edit and its device reads %s", n, step.name,
                MDR::Describe(s).c_str());
        PS::Mark("host_done", "F");
        return false;
    }
    MS::SentRecord answer;
    const uint32_t after = base.statesSent + base.sendsRefused;
    if (!WaitGT("the host's lane's answer to the edit", kStepSec, [&] { return AnswerOf(d.key, after, step.expect, answer); })) return false;
    if (answer.keptBack) {
        RV::Say(TagOf(arm), RV::Outcome::Fail, "step %d (%s): the host took the edit and its answer was never sent (kept back)", n,
                step.name);
        PS::Mark("host_done", "F");
        return false;
    }
    UE_LOGI("media-drill: HOST step %d (%hs) taken, reads %hs, answered", n, step.name, MDR::Describe(s).c_str());
    PS::Mark(Numbered("h", n).c_str());
    base = Counters();
    return true;
}

// HOST: the host's own pick, and its lane's send of it.
bool HostPicks(Arm arm, const Device& d, const MS::Counters& base) {
    MDR::OpenInterface(d.key);
    if (!PS::WaitFor("the host's interface open", 30, [] { return MDR::InterfaceUp(); })) return false;
    if (d.tv) {
        MDR::SetChannel(2);
        if (!WaitGT("the host's TV on channel 2", 30, [&] {
                MDR::MD::State s;
                void* device = MDR::Find(d.key);
                return device && MDR::MD::Read(device, s) && s.channel == 2;
            }))
            return false;
    }
    MDR::Pick(d.key, d.b, true);
    MDR::CloseInterface();
    MS::SentRecord answer;
    const uint32_t after = base.statesSent + base.sendsRefused;
    if (!WaitGT("the host's lane's send of its pick", kStepSec, [&] { return AnswerOf(d.key, after, HostPickExpect(d), answer); })) return false;
    if (answer.keptBack) {
        RV::Say(TagOf(arm), RV::Outcome::Fail, "the host's pick was never sent to the client (kept back)");
        PS::Mark("host_done", "F");
        return false;
    }
    UE_LOGI("media-drill: HOST picked track b and its lane sent it");
    PS::Mark("hostpick");
    return true;
}

// HOST: spawns or finds the device for `arm` and tells the client; false with INVALID said when it cannot.
bool Place(Arm arm, Device& d) {
    d.tv = arm == Arm::Tv;
    if (arm == Arm::Atv) {
        void* atv = nullptr;
        OnGameThread([&] {
            if (!A::EnsureResolved()) return;
            A::ForEachAtv([](void* ctx, void* actor, int32_t) { if (!*static_cast<void**>(ctx)) *static_cast<void**>(ctx) = actor; }, &atv);
            if (!atv) return;
            const std::wstring k = A::GetKeyString(atv);
            if (!k.empty() && k != L"None") d.key = "atv:" + std::string(k.begin(), k.end());
        });
        if (d.key.empty()) {
            RV::Say(TagOf(arm), RV::Outcome::Invalid, "no ATV with a key in the host's world");
            return false;
        }
        if (!WaitGT("the ATV's radio", 60, [&] { return MDR::Find(d.key) != nullptr; })) return false;
    } else {
        d.key = MDR::Spawn(d.tv, 0.f);
        if (d.key.empty()) {
            RV::Say(TagOf(arm), RV::Outcome::Invalid, "the host's device could not be placed or has no key");
            return false;
        }
        if (!WaitGT("the placed device known to the lane and past its BeginPlay", 30, [&] { return MDR::IsReady(d.key); })) return false;
        if (d.tv) MDR::PowerOn(d.key);
    }
    if (!MDR::Catalog(d.key, d.a, d.b)) {
        RV::Say(TagOf(arm), RV::Outcome::Invalid, "this peer's catalog for the device does not hold two different tracks (%llu, %llu)",
                static_cast<unsigned long long>(d.a), static_cast<unsigned long long>(d.b));
        return false;
    }
    PS::Mark("placed", d.key + " " + std::to_string(d.a) + " " + std::to_string(d.b));
    return true;
}

void RunHost(Arm arm) {
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    if (!MDR::PrepareCatalog(TagOf(arm))) return;
    Device d;
    if (!Place(arm, d)) return;
    if (!PS::Await("copy", kStepSec)) return;
    MS::Counters base = Counters();
    const std::vector<Step> steps = ClientSteps(d);
    for (size_t i = 0; i < steps.size(); ++i)
        if (!HostTakes(arm, static_cast<int>(i) + 1, steps[i], d, base)) return;
    if (!HostPicks(arm, d, base)) return;
    std::string ticks;
    if (!AwaitSignal("conv", "client_done", ticks)) return;
    MDR::MD::State s;
    if (!ReadDevice(d.key, s)) {
        RV::Say(TagOf(arm), RV::Outcome::Invalid, "the host's device could not be read after its pick");
        return;
    }
    const int64_t apart = std::stoll(ticks) - s.ticks;
    if (apart >= kTimeSlackTicks || apart <= -kTimeSlackTicks) {
        RV::Say(TagOf(arm), RV::Outcome::Fail, "the client's copy reads %lld s from the host's track time (at most 5)",
                static_cast<long long>(apart / 10000000));
        PS::Mark("host_done", "F");
        return;
    }
    RV::Say(TagOf(arm), RV::Outcome::Pass, "every edit of the client's was taken by the host and answered, and the host's own pick reached the copy (%lld s apart)",
            static_cast<long long>(apart / 10000000));
    PS::Mark("host_done", "P");
    UE_LOGI("media-drill: DONE on host");
}

void RunClient(Arm arm) {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return;
    if (!MDR::PrepareCatalog(TagOf(arm))) return;
    PS::Mark("client_ready");
    std::string text;
    if (!PS::AwaitText("placed", text, kStepSec)) return;
    Device d;
    d.tv = arm == Arm::Tv;
    char key[160] = {};
    unsigned long long a = 0, b = 0;
    if (sscanf_s(text.c_str(), "%159s %llu %llu", key, static_cast<unsigned>(sizeof(key)), &a, &b) != 3) {
        RV::Say(TagOf(arm), RV::Outcome::Invalid, "the host's placed text '%s' does not parse", text.c_str());
        return;
    }
    d.key = key;
    d.a = a;
    d.b = b;
    if (!WaitGT("the copy of the device, past its BeginPlay", 60, [&] { return MDR::IsReady(d.key); })) return;
    uint64_t first = 0, second = 0;
    if (!MDR::Catalog(d.key, first, second) || first != d.a || second != d.b) {
        RV::Say(TagOf(arm), RV::Outcome::Invalid, "this peer's catalog for the device differs from the host's (%llu, %llu against %llu, %llu)",
                static_cast<unsigned long long>(first), static_cast<unsigned long long>(second), a, b);
        return;
    }
    if (d.tv) MDR::PowerOn(d.key);
    PS::Mark("copy");

    // The lane reads a device's interface when it is open, so the edits wait until it has.
    const MS::Counters w0 = Counters();
    MDR::OpenInterface(d.key);
    if (!PS::WaitFor("the device's interface open on the client (a TV's needs its own dynamic material)", 30, [] { return MDR::InterfaceUp(); })) return;
    if (!WaitGT("the client's lane reading the open interface", kStepSec, [&] { return MS::Read().watching > w0.watching; })) return;
    const std::vector<Step> steps = ClientSteps(d);
    for (size_t i = 0; i < steps.size(); ++i)
        if (!ClientEdit(arm, static_cast<int>(i) + 1, steps[i])) return;
    MDR::CloseInterface();

    // The host's own pick: no edit of this copy stands in its place, so it reads what the host's state moved it to.
    const MS::Counters c0 = Counters();
    std::string said;
    if (!AwaitSignal("hostpick", "host_done", said)) return;
    if (!WaitGT("the host's state naming its pick, taken and settled here", kStepSec, [&] {
            const MS::Counters c = MS::Read();
            return c.taken > c0.taken && c.lastTrack == d.b && c.unsettled == 0;
        }))
        return;
    MDR::MD::State s;
    const Expect want = HostPickExpect(d);
    if (!ReadDevice(d.key, s) || !MDR::Matches(s, want)) {
        RV::Say(TagOf(arm), RV::Outcome::Fail, "the host's pick reached this peer and the copy reads %s", MDR::Describe(s).c_str());
        PS::Mark("client_done", "F");
        return;
    }
    UE_LOGI("media-drill: CLIENT the copy follows the host's pick: %hs", MDR::Describe(s).c_str());
    PS::Mark("conv", std::to_string(s.ticks));
    UE_LOGI("media-drill: DONE on client");
}

// ---- join ----

struct Pair {
    std::string radio, tv;
    uint64_t radioTrack = 0, tvTrack = 0;
};

Expect RadioExpect(const Pair& p) { return {MDR::kKeepChannel, p.radioTrack, false, 0, false}; }
Expect TvExpect(const Pair& p) { return {1, p.tvTrack, false, -1, false}; }

// Game thread: both devices read what they must.
bool PairReadsGT(const Pair& p) {
    MDR::MD::State r, t;
    void* const radio = MDR::Find(p.radio);
    void* const tv = MDR::Find(p.tv);
    return radio && tv && MDR::MD::Read(radio, r) && MDR::MD::Read(tv, t) && MDR::Matches(r, RadioExpect(p)) &&
           MDR::Matches(t, TvExpect(p));
}

void RunJoinHost() {
    const char* const tag = TagOf(Arm::Join);
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!MDR::PrepareCatalog(tag)) return;
    Pair p;
    p.radio = MDR::Spawn(false, 0.f);
    p.tv = MDR::Spawn(true, 120.f);
    if (p.radio.empty() || p.tv.empty()) {
        RV::Say(tag, RV::Outcome::Invalid, "the host's radio or TV could not be placed or has no key");
        return;
    }
    if (!WaitGT("both devices known to the lane and past their BeginPlay", 30, [&] { return MDR::IsReady(p.radio) && MDR::IsReady(p.tv); })) return;
    MDR::PowerOn(p.tv);
    uint64_t other = 0;
    if (!MDR::Catalog(p.radio, p.radioTrack, other) || !MDR::Catalog(p.tv, p.tvTrack, other)) {
        RV::Say(tag, RV::Outcome::Invalid, "this peer's catalogs do not hold two different tracks for a radio and a TV");
        return;
    }
    // Stopped, so no heartbeat tells the joiner: only the lane's answer at its ready edge can.
    MDR::Pick(p.radio, p.radioTrack, false);
    MDR::Pick(p.tv, p.tvTrack, false, 1);
    // Open, not only named: a track the player cannot open leaves its row set and the device reads as if it held it.
    if (!WaitGT("both devices open on their tracks, stopped", kStepSec, [&] {
            return PairReadsGT(p) && MDR::IsOpen(p.radio) && MDR::IsOpen(p.tv);
        }))
        return;
    UE_LOGI("media-drill: HOST radio %hs and TV %hs hold their tracks, stopped", p.radio.c_str(), p.tv.c_str());
    PS::Mark("running");
    if (!PS::Await("client_done", kStepSec)) return;
    const uint32_t gen = rejoin::FirstLifeGen();
    PS::Mark("host_ack");
    MS::Counters at{};
    if (!rejoin::AwaitNextLifeReady(gen, [&] { at = MS::Read(); })) return;
    // The lane polls four times a second: its first poll after the edge sends every device again, or the red keeps them back.
    if (!WaitGT("the host's first poll after the ready edge", kStepSec, [&] { return MS::Read().polls > at.polls; })) return;
    // The lane can only send what the devices hold: one that lost its track since the host set it is not this lane's fault.
    MDR::MD::State radioNow, tvNow;
    bool held = false, radioRead = false, tvRead = false;
    OnGameThread([&] {
        held = PairReadsGT(p);
        void* const radio = MDR::Find(p.radio);
        void* const tv = MDR::Find(p.tv);
        radioRead = radio && MDR::MD::Read(radio, radioNow);
        tvRead = tv && MDR::MD::Read(tv, tvNow);
    });
    if (!held) {
        RV::Say(tag, RV::Outcome::Invalid, "the host's devices no longer hold the tracks they were set to at the client's ready edge: radio %s, TV %s",
                radioRead ? MDR::Describe(radioNow).c_str() : "unreadable", tvRead ? MDR::Describe(tvNow).c_str() : "unreadable");
        return;
    }
    const MS::Counters c = Counters();
    const uint32_t sent = c.statesSent - at.statesSent;
    UE_LOGI("media-drill: HOST the rejoined client's world is up; %u state(s) sent after its edge, %u kept back", sent,
            c.sendsRefused - at.sendsRefused);
    // Decided at that poll: each device's own record must hold a send after the edge, of its own state, not kept back.
    MS::SentRecord radioSent, tvSent;
    const uint32_t after = at.statesSent + at.sendsRefused;
    bool radioOk = false, tvOk = false;
    OnGameThread([&] {
        radioOk = AnswerOf(p.radio, after, RadioExpect(p), radioSent);
        tvOk = AnswerOf(p.tv, after, TvExpect(p), tvSent);
    });
    if (!radioOk || !tvOk || radioSent.keptBack || tvSent.keptBack) {
        RV::Say(tag, RV::Outcome::Fail, "the host's first poll after the client's ready edge sent the joiner %s%s",
                radioOk && !radioSent.keptBack ? "" : "no state of the stopped radio ", tvOk && !tvSent.keptBack ? "" : "no state of the stopped TV");
        return;
    }
    PS::Mark("edge", p.radio + " " + p.tv + " " + std::to_string(p.radioTrack) + " " + std::to_string(p.tvTrack) + " " + std::to_string(sent));
    std::string done;
    if (!PS::AwaitText("rejoin_done", done, kStepSec)) return;
    if (done[0] == 'P')
        RV::Say(tag, RV::Outcome::Pass, "the rejoined client's radio and TV read their tracks (%u state(s) sent after its edge)", sent);
    UE_LOGI("media-drill: JOIN DONE on host");
}

void RunJoinClient() {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return;
    PS::Mark("client_ready");
    if (!PS::Await("running", kStepSec)) return;
    PS::Mark("client_done");
    PS::Await("host_ack", 60);
    rejoin::LeaveForRejoin("media drill: life 1 leaves for the rejoin");
    UE_LOGI("media-drill: DONE on client");
}

void RunRejoin() {
    const char* const tag = TagOf(Arm::Join);
    if (!disc_drill::HostPuppetUp()) return;
    std::string text;
    if (!PS::AwaitText("edge", text, kStepSec)) return;
    char radio[160] = {}, tv[160] = {};
    unsigned long long rt = 0, tt = 0;
    unsigned sent = 0;
    if (sscanf_s(text.c_str(), "%159s %159s %llu %llu %u", radio, static_cast<unsigned>(sizeof(radio)), tv,
                 static_cast<unsigned>(sizeof(tv)), &rt, &tt, &sent) != 5) {
        RV::Say(tag, RV::Outcome::Invalid, "the host's edge text '%s' does not parse", text.c_str());
        return;
    }
    Pair p;
    p.radio = radio;
    p.tv = tv;
    p.radioTrack = rt;
    p.tvTrack = tt;
    if (!MDR::PrepareCatalog(tag)) return;
    if (!WaitGT("the copies of the radio and the TV, past their BeginPlay", 60, [&] { return MDR::IsReady(p.radio) && MDR::IsReady(p.tv); })) return;
    MDR::PowerOn(p.tv);
    // The host sent `sent` states after the edge: once this peer has taken that many and every copy has settled, what a copy
    // reads is what it will read, and a copy that is not on its track is a state the host did not send.
    if (!WaitGT("the host's states taken and settled, or both copies on their tracks", kStepSec, [&] {
            const MS::Counters c = MS::Read();
            return (c.taken >= sent && c.unsettled == 0) || PairReadsGT(p);
        }))
        return;
    bool ok = false;
    OnGameThread([&] { ok = PairReadsGT(p); });
    UE_LOGI("media-drill: REJOIN the radio and the TV read their tracks=%d", ok ? 1 : 0);
    if (!ok) RV::Say(tag, RV::Outcome::Fail, "the host sent %u state(s) after the edge and this peer's radio or TV is not on its track", sent);
    PS::Mark("rejoin_done", ok ? "P" : "F");
    UE_LOGI("media-drill: REJOIN DONE");
}

}  // namespace

DWORD WINAPI MediaDeviceDrillThread(LPVOID /*arg*/) {
    const Arm arm = ArmOf();
    if (!PS::Begin(TagOf(arm))) return 0;
    if (!IsClientRole()) {
        if (arm == Arm::Join) RunJoinHost();
        else RunHost(arm);
    } else if (arm != Arm::Join) {
        RunClient(arm);
    } else if (coop::config::ReadEnv("VOTVCOOP_MEDIA_DRILL_REJOIN") == "1") {
        RunRejoin();
    } else {
        RunJoinClient();
    }
    return 0;
}

}  // namespace harness::autotest
