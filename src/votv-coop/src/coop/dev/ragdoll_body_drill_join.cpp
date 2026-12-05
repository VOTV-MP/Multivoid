// coop/dev/ragdoll_body_drill_join.cpp -- the ragdoll drill's arms with ONE long fall (see coop/dev/ragdoll_body_drill.h): join, join2
// and longflop. A peer lies down with its auto get-up off and stays down while another peer judges the fall: the joiner of a fall
// that began before it joined (join: the host lies and the client joins; join2: the first client lies and a second joins), or a
// viewer that reports a 60 s fall (longflop, never judged). Words: the judge's Risen (the rise and its place judged) lets the lying
// peer up (join: directly; join2: through the host's GetUp), the judge's Done (the end and the recover judged) closes the arm.
// The 60 s of longflop is the measurement's own length.

#include "ragdoll_body_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <string>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace E = ue_wrap::engine;

constexpr uint64_t kLongFlopMs = 60000, kReadyBoundMs = 300000, kTakeBoundMs = 5000;
constexpr int kRound = 1;

bool g_pending = false, g_lying = false, g_staged = false, g_up = false, g_relayed = false, g_readySent = false;
bool g_armed = false, g_reported = false, g_assetOk = false, g_endSaid = false;
uint64_t g_startMs = 0, g_downMs = 0, g_riseMs = 0, g_sleepMs = 0;

Arm A() { return ArmOf(); }

// Who lies and who judges in this arm.
bool Lies() { return (A() == Arm::Join && IsHost()) || (A() == Arm::Join2 && MySlot() == 1) || (A() == Arm::LongFlop && IsHost()); }
bool Judges() { return (A() == Arm::Join && !IsHost()) || (A() == Arm::Join2 && MySlot() == 2) || (A() == Arm::LongFlop && !IsHost()); }
int LyerSlot() { return A() == Arm::Join2 ? 1 : 0; }
bool Plush() { return coop::config::ResolveFlag(::coop::config_registry::rows::world_ragdoll_plush); }

void GetUp(const char* why) {
    g_up = true;
    const bool ok = Local() && E::ForceMainPlayerGetUp(Local());
    Fact("got up (forceGetUp ok=%d) %s", ok ? 1 : 0, why);
}

void LyerTick() {
    void* const local = Local();
    if (!g_lying) {
        if (A() == Arm::LongFlop) {
            if (!g_readySent) {
                if (!Ready()) return;
                g_readySent = true;
                Tell(Word::Ready, 1, 0);
            }
            if (!Heard(Word::Ready, 0)) return;
        } else if (!g_pending) {
            return;
        }
        if (!local) return;
        if (!SetAutoGetup(false)) return;
        if (!E::SetMainPlayerRagdollMode(local, true, false, false)) {
            Invalid("the game's ragdoll verb did not run on the lying peer");
            return;
        }
        g_lying = true;
        g_downMs = NowMs();
        return;
    }
    if (!g_staged) {
        if (LocalRagdolling() && E::GetLocalRagdollBodyMesh(local)) {
            g_staged = true;
            Fact("STAGED: this peer lies down with its auto get-up off, its ragdoll stream is up (the joiner may come)");
        } else if (NowMs() - g_downMs > kTakeBoundMs) {
            Invalid("the game's ragdoll verb ran and the local player never fell");
        }
        return;
    }
    // The lying peer's ragdoll ending before the drill's own get-up is the game's: the flag's state at that moment says whether
    // the hold was undone.
    if (!g_up && !g_endSaid && !LocalRagdolling()) {
        g_endSaid = true;
        SayAutoGetup("at the moment this peer's ragdoll ended on its own");
    }
    switch (A()) {
    case Arm::Join:
        if (!g_up && Heard(Word::Risen, kRound)) GetUp("after the joiner's rise");
        if (g_up && Heard(Word::Done, kRound)) Pass("the joiner judged the rise, its place and the end (%s)", Plush() ? "plush" : "body");
        break;
    case Arm::Join2:
        if (!g_up && Heard(Word::GetUp, kRound)) GetUp("after the second joiner's rise");
        break;
    default:
        if (!g_up && Heard(Word::Enough, kRound)) GetUp("after the viewer's 60 s report");
        if (g_up && Heard(Word::Done, kRound)) {
            int slept = 0;
            Heard(Word::Done, kRound, &slept);
            // The viewer judged the rise's place, the end's place, the recover and the receive caps (honest); the sleep is a report.
            Pass("longflop judged: honest, the rise's place, the end's place and the recover held. Reported, not judged: the body %s "
                 "within the 60 s (see the viewer's ragdoll_drill longflop line)", slept > 0 ? "slept" : "never slept");
        }
        break;
    }
}

ViewSpec SpecFor() {
    ViewSpec s;
    s.slot = LyerSlot();
    s.plush = Plush();
    s.judgeMotion = false;
    s.lyingAtArm = A() != Arm::LongFlop;  // longflop's lying peer lies down after the viewer's ready word
    s.snapshot = A() == Arm::LongFlop;
    s.riseMaxCm = s.plush ? 30.f : 40.f;
    s.endMaxCm = 40.f;
    return s;
}

// longflop: after the rise, whether the body's bodies are awake, and when they first were not.
void ReadSleep(uint64_t now) {
    void* const mesh = ViewMesh();
    bool awake = true;
    if (mesh && E::ReadAnyBodyAwake(mesh, awake) && !awake && g_sleepMs == 0) g_sleepMs = now;
    if (!g_reported && g_riseMs != 0 && now - g_riseMs >= kLongFlopMs) {
        g_reported = true;
        Fact("longflop: after %llu s the body is %s%s (first asleep %.1f s after the rise)", static_cast<unsigned long long>(kLongFlopMs / 1000),
             awake ? "awake" : "asleep", mesh ? "" : " (no body read)", g_sleepMs ? static_cast<double>(g_sleepMs - g_riseMs) / 1000.0 : -1.0);
        Tell(Word::Enough, 0, kRound);
    }
}

void JudgeTick() {
    if (!g_armed) {
        if (!Ready()) {
            if (NowMs() - g_startMs > kReadyBoundMs) Invalid("this peer's world never became ready");
            return;
        }
        if (!g_assetOk && !CheckAsset()) return;
        g_assetOk = true;
        ViewArm(SpecFor());
        g_armed = true;
        Fact("armed: judging the fall of slot %d (%s)", LyerSlot(), Plush() ? "plush" : "body");
        if (A() == Arm::LongFlop) Tell(Word::Ready, 0, 0);
        return;
    }
    ViewTick();
    if (Finished()) return;
    const uint64_t now = NowMs();
    if (ViewTake(ViewEvent::Risen)) {
        g_riseMs = now;
        if (A() != Arm::LongFlop) Tell(Word::Risen, 0, kRound);
    }
    ViewTake(ViewEvent::Enough);
    if (A() == Arm::LongFlop) ReadSleep(now);
    ViewTake(ViewEvent::Ended);
    if (ViewTake(ViewEvent::Recovered)) {
        if (!CheckHonest()) return;
        Tell(Word::Done, 0, kRound, g_sleepMs != 0 ? 1 : 0);
    }
}

}  // namespace

void JoinMilestone(const char* milestone) {
    const std::string m = milestone ? milestone : "";
    if (A() == Arm::Join && m == "hosting") g_pending = true;
    if (A() == Arm::Join2 && m == "joined") g_pending = MySlot() == 1;
}

void JoinTick() {
    if (g_startMs == 0) g_startMs = NowMs();
    if (Lies()) LyerTick();
    else if (Judges()) JudgeTick();
    else if (A() == Arm::Join2 && IsHost()) {
        // The host between the two clients: the second's rise lets the first up, and its end closes the arm.
        if (!g_relayed && Heard(Word::Risen, kRound)) {
            g_relayed = true;
            Tell(Word::GetUp, 1, kRound);
        }
        // The host clamps the first client's poses on receipt, before it relays them: its counters judge that leg.
        if (Heard(Word::Done, kRound) && CheckHonest())
            Pass("the second joiner judged the rise, its place and the end (%s)", Plush() ? "plush" : "body");
    }
}

void JoinReset() {
    g_pending = g_lying = g_staged = g_up = g_relayed = g_readySent = g_armed = g_reported = g_assetOk = g_endSaid = false;
    g_startMs = g_downMs = g_riseMs = g_sleepMs = 0;
}

}  // namespace coop::dev::ragdoll_body_drill::detail
