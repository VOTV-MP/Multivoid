// harness/autotest/autotest_grime_fence.cpp -- TEST-ONLY: what the grime twin arms share (config spill_drill; the arms are
// autotest_grime_twin.cpp and autotest_grime_class.cpp): the verdict, the host's carrier of its decals, the client's compare of
// them, and the fences that order the two peers.
//
// A decal is judged by its element. The host sends, per decal, `<eid> <clsHash hex> <value> <x y z bits hex> <q0..q3>`
// (peer_signal's folder, one line of ';'-joined records); the client must hold a decal bound to each id (grime_decal_client), of
// the host's class, at the host's value, and in crack_twins turned the same way (|dot| of the quaternions, re-normalized, at least
// 0.9999). Both peers read at a FENCE, so what the host sent before it has been applied:
//   host-origin   the host lays a marker mark with the game's own falling body, away from every stroke; the client reads at the spill
//                 tick that has met the marker's word, since the lane applies its inbox in arrival order (spill_sync).
//   client-origin the client sends a drill marker (kGrimeStrokes) behind its asks; the host's judge says `grime-judge: fence` once its
//                 queue for the slot is empty, and the host then lays the marker mark.
// A FAIL is said at the first fence that differs, by the peer that read it, and no later leg runs. Every INVALID and FAIL of the
// grime arms, a bound or a refused walk included, leaves the `gt_stop` carrier, and every wait of both peers ends on it without a
// second verdict. A bound only says INVALID.

#include "autotest_grime_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/dev/drill_marker.h"
#include "coop/interactables/grime_decal_client.h"
#include "coop/interactables/grime_decal_host.h"
#include "coop/interactables/grime_decal_wire.h"
#include "coop/interactables/grime_judge.h"
#include "coop/player/item_activate.h"   // HashClassName
#include "coop/world/spill_sync.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace G = ue_wrap::grime;
namespace GC = coop::grime_decal_client;
namespace GH = coop::grime_decal_host;
namespace R = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace PS = harness::autotest::peer_signal;
namespace W = coop::grime_decal_wire;
using PS::Mark;

constexpr float kValueEps = 0.01f;     // a value crosses the wire as the float it is; this is the carrier line's rounding and no more
constexpr float kTurnDot = 0.9999f;    // |dot| of two unit quaternions: one orientation read twice is within the quantizing's 1e-9
constexpr int kDrainBoundS = 120;      // the host's drain of its decals reaches a joined client within a hub pass or two
constexpr int kFenceBoundS = 240;      // a peer's work between two fences: a walk, a stroke, a falling body
constexpr int kMetBoundS = 60;         // the marker's word reaches the client behind what the host sent before it
constexpr int kReadyBoundS = 480;      // a client process boots, loads, joins and walks to the host
constexpr int kAckBoundS = 120;
constexpr int kJudgeBoundS = 60;

uint32_t g_metWant = 0;   // CLIENT: the host's words this client must have met by the fence it waits for

void Say(RV::Outcome o, const char* arm, const std::string& text) {
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    if (o == RV::Outcome::Pass) UE_LOGI("spill-drill: VERDICT %s %s: %s", word, arm, text.c_str());
    else UE_LOGW("spill-drill: VERDICT %s %s: %s", word, arm, text.c_str());
    RV::Say("spill-drill", o, "%s: %s", arm, text.c_str());
}

// The quaternion of a decal's actor, unit length with w not negative: what the host's bind carried, read on this peer.
void QuatOf(void* actor, float out[4]) {
    ue_wrap::FRotator r{};
    E::TryGetActorRotation(actor, r);
    E::RotatorToQuat(r.Pitch, r.Yaw, r.Roll, out[0], out[1], out[2], out[3]);
    W::NormalizeQuat(out);
}

// The compare, on this client's game thread: every record bound here to a decal of the host's class at the host's value (and turned
// the host's way when `orient`), and with `spot` as many decals of its class at the place as the host holds. Empty when equal.
std::string Compare(const std::string& lines, size_t count, bool orient, const Row* spot) {
    std::istringstream all(lines);
    std::string rec;
    size_t seen = 0;
    char buf[320];
    while (std::getline(all, rec, ';')) {
        if (rec.empty()) continue;
        ++seen;
        unsigned eid = 0, cls = 0, bits[3] = {};
        float value = 0.f;
        int q[4] = {};
        std::istringstream in(rec);
        in >> std::dec >> eid >> std::hex >> cls >> std::dec >> value >> std::hex >> bits[0] >> bits[1] >> bits[2] >> std::dec >> q[0] >>
            q[1] >> q[2] >> q[3];
        if (in.fail()) return "a carrier record is unreadable: " + rec;
        void* const d = GC::ActorOf(static_cast<uint16_t>(eid));
        if (!d) {
            std::snprintf(buf, sizeof(buf), "decal %zu of the host's (element %u, class hash %08x) has no decal bound to it here", seen,
                          eid, cls);
            return buf;
        }
        const std::wstring name = R::ClassNameOf(d);
        if (coop::item_activate::HashClassName(name.c_str()) != cls) {
            std::snprintf(buf, sizeof(buf), "element %u is bound to a %ls here, not a decal of the host's class (hash %08x)", eid,
                          name.c_str(), cls);
            return buf;
        }
        float mine = 0.f;
        if (!G::ReadProcess(d, mine)) {
            std::snprintf(buf, sizeof(buf), "the %ls bound to element %u does not read its value", name.c_str(), eid);
            return buf;
        }
        if (std::fabs(mine - value) > kValueEps) {
            std::snprintf(buf, sizeof(buf), "element %u (%ls) holds %.2f here and %.2f on the host", eid, name.c_str(),
                          static_cast<double>(mine), static_cast<double>(value));
            return buf;
        }
        if (!orient) continue;
        float host[4], here[4];
        const int16_t packed[4] = {static_cast<int16_t>(q[0]), static_cast<int16_t>(q[1]), static_cast<int16_t>(q[2]),
                                   static_cast<int16_t>(q[3])};
        W::UnpackQuat(packed, host);
        QuatOf(d, here);
        const float dot = W::QuatAbsDot(host, here);
        if (dot < kTurnDot) {
            std::snprintf(buf, sizeof(buf), "element %u (%ls) is turned |dot| %.5f from the host's decal (it must be %.4f or more): "
                          "the bound decal is another one of the place", eid, name.c_str(), static_cast<double>(dot),
                          static_cast<double>(kTurnDot));
            return buf;
        }
    }
    if (spot) {
        const size_t here = AtSpot(*spot).size();
        if (here != count) {
            std::snprintf(buf, sizeof(buf), "%zu decal(s) of %ls stand at the place here, the host's %zu", here, spot->cls.c_str(), count);
            return buf;
        }
    }
    return std::string();
}

// Stop, unless the other peer's stop already stands: a wait that ended on that one has no reason of its own to leave.
void StopUnlessStopped(const std::string& why) {
    std::string seen;
    if (!PS::Peek("gt_stop", seen)) Stop(why);
}

}  // namespace

void Stop(const std::string& why) { Mark("gt_stop", why.substr(0, why.find('\n'))); }

void Pass(const char* arm, const std::string& text) { Say(RV::Outcome::Pass, arm, text); }

void Fail(const char* arm, const std::string& text) {
    Say(RV::Outcome::Fail, arm, text);
    Stop(text);
}

void Invalid(const char* arm, const std::string& text) {
    Say(RV::Outcome::Invalid, arm, text);
    Stop(text);
}

bool AwaitCarrier(const char* name, std::string& out, int seconds) {
    bool stopped = false;
    const bool got = PS::WaitFor(name, seconds, [&] {
        std::string s;
        if (PS::Peek("gt_stop", s)) {
            stopped = true;
            return true;
        }
        return PS::Peek(name, out);
    });
    if (!got) Stop(std::string(name) + " not within " + std::to_string(seconds) + "s");   // the wait said the INVALID
    return got && !stopped;
}

bool AwaitState(const char* what, int seconds, const std::function<bool()>& pred, bool* bound) {
    bool stopped = false;
    const bool got = PS::WaitFor(what, seconds, [&] {
        std::string s;
        if (PS::Peek("gt_stop", s)) return stopped = true;
        bool held = false;
        OnGameThread([&] { held = pred(); });
        return held;
    }, bound == nullptr);
    if (!got) {
        if (bound) *bound = true;
        else Stop(std::string(what) + " not within " + std::to_string(seconds) + "s");   // the wait said the INVALID
    }
    return got && !stopped;
}

bool ClientHostPuppetUp() {
    if (HostPuppetUp()) return true;
    StopUnlessStopped("the host's puppet did not come up on this client");
    return false;
}

bool HostReady() {
    coop::dev::drill_marker::Enable();
    std::string ready;
    return AwaitCarrier("client_ready", ready, kReadyBoundS);
}

bool ClientReady(const char* arm) {
    coop::dev::drill_marker::Enable();
    if (!ClientHostPuppetUp()) return false;
    if (!meet::WalkToHost("spill-drill")) {   // the walk logs its own ABORT; the host's waits end on the stop
        StopUnlessStopped("this client could not walk to the host");
        return false;
    }
    uint32_t seq = 0;
    bool bound = false;
    if (!AwaitState("the host's drain of its decals to be applied here (DecalDrainDone)", kDrainBoundS,
                    [&] { return GC::DrainDoneApplied(seq); }, &bound)) {
        if (bound) Invalid(arm, "the host's drain of its decals was never applied here (no DecalDrainDone)");
        return false;
    }
    Mark("client_ready");
    return true;
}

std::string HostLines(const DecalsFn& decalsAt, size_t& count, std::string& why) {
    std::string out;
    OnGameThread([&] {
        const std::vector<void*> decals = decalsAt();
        count = decals.size();
        for (void* const d : decals) {
            const coop::element::ElementId eid = GH::EidOf(d);
            ue_wrap::FVector at{};
            float value = 0.f;
            if (eid == coop::element::kInvalidId) {
                why = "the host holds no element for a decal at the place (its pass has not minted it)";
                return;
            }
            if (!E::TryGetActorLocation(d, at) || !G::ReadProcess(d, value)) {
                why = "a host decal's place or value does not read";
                return;
            }
            ue_wrap::FRotator r{};
            E::TryGetActorRotation(d, r);
            float turn[4] = {};
            E::RotatorToQuat(r.Pitch, r.Yaw, r.Roll, turn[0], turn[1], turn[2], turn[3]);
            int16_t q[4] = {};
            W::PackQuat(turn, q);
            uint32_t bits[3];
            std::memcpy(&bits[0], &at.X, sizeof(uint32_t));
            std::memcpy(&bits[1], &at.Y, sizeof(uint32_t));
            std::memcpy(&bits[2], &at.Z, sizeof(uint32_t));
            char rec[200];
            std::snprintf(rec, sizeof(rec), "%u %x %.4f %x %x %x %d %d %d %d", static_cast<unsigned>(eid),
                          coop::item_activate::HashClassName(R::ClassNameOf(d).c_str()), static_cast<double>(value), bits[0], bits[1],
                          bits[2], q[0], q[1], q[2], q[3]);
            out += (out.empty() ? "" : ";") + std::string(rec);
        }
    });
    return why.empty() ? out : std::string();
}

bool HostFence(const char* arm, int k, size_t extraWords, const ue_wrap::FVector& clear, const DecalsFn& decalsAt) {
    std::string why;
    size_t count = 0;
    const std::string lines = HostLines(decalsAt, count, why);
    if (!why.empty()) {
        Invalid(arm, "fence " + std::to_string(k) + ": " + why);
        return false;
    }
    size_t marks = 0;
    if (!FenceBody(clear, marks, why)) {
        Invalid(arm, "fence " + std::to_string(k) + ": " + why);
        return false;
    }
    char name[24], ack[24];
    std::snprintf(name, sizeof(name), "gt%d", k);
    std::snprintf(ack, sizeof(ack), "gt%d_ok", k);
    UE_LOGI("spill-drill: %s: fence %d -- %zu decal(s) sent, %zu marker word(s) after %zu earlier", arm, k, count, marks, extraWords);
    Mark(name, std::to_string(extraWords + marks) + " " + std::to_string(count) + " " + lines);
    std::string answer;
    return AwaitCarrier(ack, answer, kAckBoundS);
}

void HostEnd(const char* arm, const std::string& text) {
    Pass(arm, text);
    Mark("gt_end", "PASS");
}

void ClientBegin() {
    uint32_t met = 0;
    OnGameThread([&] { met = coop::spill_sync::Blood().met; });
    g_metWant = met;
}

void ClientArmed() {
    ClientBegin();
    Mark("gt_armed");
}

bool HostAwaitArmed() {
    std::string armed;
    return AwaitCarrier("gt_armed", armed, kAckBoundS);
}

bool ClientLoop(const char* arm, bool orient, const Row* spot, int firstFence, int lastFence) {
    for (int k = firstFence; lastFence == 0 || k <= lastFence; ++k) {
        char name[24], ack[24];
        std::snprintf(name, sizeof(name), "gt%d", k);
        std::snprintf(ack, sizeof(ack), "gt%d_ok", k);
        std::string text;
        bool stopped = false, ended = false;
        const bool arrived = PS::WaitFor(name, kFenceBoundS, [&] {
            std::string s;
            if (PS::Peek("gt_stop", s)) return stopped = true;
            if (PS::Peek(name, text)) return true;
            return ended = PS::Peek("gt_end", s);
        });
        if (!arrived) Stop(std::string(name) + " not within " + std::to_string(kFenceBoundS) + "s");   // the wait said the INVALID
        if (!arrived || stopped) return false;
        if (ended) return true;
        std::istringstream in(text);
        size_t words = 0, count = 0;
        in >> words >> count;
        std::string lines;
        std::getline(in, lines);
        lines.erase(0, lines.find_first_not_of(' '));
        g_metWant += static_cast<uint32_t>(words);
        uint32_t met = 0;
        bool metStopped = false;
        const bool metGot = PS::WaitFor("this client's lane to meet the host's words", kMetBoundS, [&] {
            std::string s;
            if (PS::Peek("gt_stop", s)) return metStopped = true;
            OnGameThread([&] { met = coop::spill_sync::Blood().met; });
            return met >= g_metWant;
        }, false);
        if (metStopped) return false;
        if (!metGot) {
            Invalid(arm, "fence " + std::to_string(k) + ": this client's lane met " + std::to_string(met) + " of the " +
                             std::to_string(g_metWant) + " words the host's marker stands behind");
            return false;
        }
        std::string differs;
        OnGameThread([&] { differs = Compare(lines, count, orient, spot); });
        if (!differs.empty()) {
            Fail(arm, "fence " + std::to_string(k) + ": " + differs);
            return false;
        }
        UE_LOGI("spill-drill: %s: fence %d -- %zu decal(s) bound here, each of the host's class and value", arm, k, count);
        Mark(ack, "ok");
    }
    return true;
}

bool ClientSendStrokesMarker(const char* arm) {
    bool sent = false;
    OnGameThread([&] {
        sent = coop::dev::drill_marker::Send(harness::session_runtime::Session(), coop::dev::drill_marker::Tag::kGrime,
                                             coop::dev::drill_marker::kGrimeStrokes);
    });
    if (!sent) Invalid(arm, "the drill marker behind this client's strokes was refused by the session");
    return sent;
}

bool HostAwaitJudgeFence(const char* arm, uint64_t base) {
    bool stopped = false;
    const bool got = PS::WaitFor("the judge's fence on the client's strokes", kJudgeBoundS, [&] {
        std::string s;
        if (PS::Peek("gt_stop", s)) return stopped = true;
        uint64_t fences = 0;
        OnGameThread([&] { fences = coop::grime_judge::GetStats().fences; });
        return fences > base;
    });
    if (!got) Stop("the judge's fence on the client's strokes not within " + std::to_string(kJudgeBoundS) + "s");   // the wait said the INVALID
    if (!got || stopped) return false;
    UE_LOGI("spill-drill: %s: the host's judge fenced the client's strokes", arm);
    return true;
}

}  // namespace harness::autotest::spill_drill
