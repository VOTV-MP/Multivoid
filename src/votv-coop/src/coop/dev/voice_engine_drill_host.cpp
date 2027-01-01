// coop/dev/voice_engine_drill_host.cpp -- the voice engine drill's listener: the HOST reads what its own master mix holds at the speaker's tone
// every tick, and each arm's verdict is decided at an event (a reading, a spurt's end or open). See coop/dev/voice_engine_drill.h.
//
// Thresholds, from two measures taken in the arm itself. The BASELINE is the largest reading over 8 ticks with no engine voice open (the
// game's own sound at the tone's frequency). The REFERENCE R is the median reading of the speaker in range, in the frames 25..75 of one spurt.
// "Past threshold" is 4x the baseline (latency) and, in near, also a quarter of R; either needs a frame appended to the wave (a reading
// before the voice has a sample is the game's own mix). "Silent" is under the larger of 4x the baseline and 5% of R (far, mute, switch: the
// voice's floor is -60 dB); far judges the MEDIAN reading of a spurt, since the game's own 3 kHz bursts reach 4x its baseline. "Heard" in
// mute is over half of R; in return, over half of the expected reading and 4x the baseline, the clock starting at an expected 10x.

#include "voice_engine_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/voice_engine_play.h"
#include "coop/voice/voice_gain.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio_stream.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace coop::dev::voice_engine_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace VE = coop::voice::engine_play;
namespace VC = coop::voice_chat;

constexpr double   kRangeCm = 1500.0;            // the voice range the arm sets on the host
constexpr double   kStepBoundMs = 300000.0;      // a phase that has not ended in this long says INVALID
constexpr double   kStageFraction = 0.6;         // within this of the range the host is already inside
constexpr int      kBaselineReads = 8;
constexpr double   kBaselineSettleMs = 300.0;    // after a spurt's end the tail of its tone plays out (235 ms at most in the runs)
constexpr double   kThresholdFactor = 4.0;
constexpr double   kThresholdFloor = 1e-6;
constexpr uint64_t kRefFromFrame = 25, kRefToFrame = 75;
constexpr size_t   kRefMinReads = 8;
constexpr double   kSilentShare = 0.05;
constexpr double   kHeardShare = 0.5;
constexpr double   kNearShare = 0.25;            // near: the reading past the threshold is a quarter of the reference at least
constexpr double   kHeardBaselineFactor = 4.0;   // a reading counts as the voice only this far over the ambient: the game's own 3 kHz bursts reach 4x
constexpr double   kShouldFactor = 10.0;         // the expected reading this far over the baseline starts the return's clock: decisively over the ambient
constexpr double   kHeardBoundMs = 300.0;        // return and mute: heard within this of the moment it should be
constexpr double   kLatencyBoundMs = 250.0;      // first decoded frame to the reading
constexpr uint64_t kMinFed = 20;                 // frames appended in a spurt that "was silent": else nothing was played to be silent
constexpr uint64_t kMuteFrame = 50;              // the unmute comes this far into the muted spurt
constexpr uint64_t kSettleFrames = 25;           // outside the range, a spurt this old has settled at its floor
constexpr size_t   kSettleReads = 8;
constexpr int      kTalkingReads = 10;

enum class Phase : int {
    Wait, Plan, Stage, Baseline, Await, RefOpen, RefCollect, RefClose,
    FarWalk, FarAwait, FarWatch,
    RetOut, RetSettle, RetIn,
    MuteAwait, MuteWatch, MuteHeard,
    SwitchApplied, SwitchAwait, SwitchWatch,
    Camcorder, EchoTail,
};
const char* PhaseName(Phase p) {
    static const char* const names[] = {"Wait", "Plan", "Stage", "Baseline", "Await", "RefOpen", "RefCollect", "RefClose", "FarWalk", "FarAwait",
                                        "FarWatch", "RetOut", "RetSettle", "RetIn", "MuteAwait", "MuteWatch", "MuteHeard", "SwitchApplied",
                                        "SwitchAwait", "SwitchWatch", "Camcorder", "EchoTail"};
    return names[static_cast<int>(p)];
}

struct State {
    Phase phase = Phase::Wait;
    double phaseMs = 0;
    bool analysing = false;
    Plan plan;
    double range = 0;
    std::vector<double> baselineReads, refReads, farReads;
    double baseline = 0, ref = 0, refDist = 0, refDz = 0;
    uint32_t spurtId = 0, retSpurt = 0, engineOpened = 0;
    bool prevOpen = false, adopted = false, talkingSeen = false;
    double closedAtMs = 0, clockMs = 0;
    int talkingReads = 0, settleReads = 0;
    bool rangeSet = false, throughSet = false, wallsOff = false;   // rows this arm set, to be reset
};
State g;

double Median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

void Go(Phase p, double now) {
    g.phase = p;
    g.phaseMs = now;
    Info("phase %s", PhaseName(p));
}

double ThresholdNear() {
    const double fromRef = ArmOf() == Arm::Near ? kNearShare * g.ref : 0.0;
    return (std::max)((std::max)(kThresholdFactor * g.baseline, fromRef), kThresholdFloor);
}
double SilentBelow() { return (std::max)(kThresholdFactor * g.baseline, kSilentShare * g.ref); }

// The host-to-speaker distance and the speaker's height over the host; false when a location did not read.
bool Distance(void* player, void* emitter, double& dist, double& dz) {
    ue_wrap::FVector a{}, b{};
    if (!E::TryGetActorLocation(player, a) || !E::TryGetActorLocation(emitter, b)) return false;
    const double dx = b.X - a.X, dy = b.Y - a.Y;
    dz = static_cast<double>(b.Z) - a.Z;
    dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    return true;
}

bool AnyOtherOpen() {
    for (int channel = 0; channel < coop::voice::kChannels; ++channel)
        if (channel != coop::voice::MouthOf(kSpeakerSlot) && VE::StatusOf(channel).open) return true;
    return false;
}

// A speaker's spurt that opened after the one acted on last: adopted, so the next call answers false until another opens.
bool AdoptNewSpurt(const VE::ChannelStatus& st) {
    if (!st.open || st.spurtsOpened <= g.spurtId) return false;
    g.spurtId = st.spurtsOpened;
    return true;
}

bool Closed(const VE::ChannelStatus& st) { return !st.open && st.spurtsClosed >= g.spurtId; }

}  // namespace

// What the arm changed goes back: the speaker's volume, the range and the output setting (their ini lines too).
void Restore() {
    VC::SetSlotVolume(kSpeakerSlot, 1.0f);
    if (g.rangeSet) coop::config::ResetValue(::coop::config_registry::rows::voice_distance_cm);
    if (g.throughSet) coop::config::ResetValue(::coop::config_registry::rows::voice_through_game);
    if (g.wallsOff) coop::config::ResetServerRowForSession(::coop::config_registry::rows::voice_walls.row);
    g.rangeSet = g.throughSet = g.wallsOff = false;
    RadioRestore();
    IndoorRestore();
    WallsRestore();
    EchoRestore();
    if (g.analysing) {
        if (void* const player = coop::players::Registry::Get().Local()) E::StopMasterAnalysis(player);
        g.analysing = false;
    }
}

void HostReset() {
    Restore();
    g = State{};
}

void HostTick(coop::net::Session& session) {
    // The speaker's tone is its own row, not the host's: nothing is judged before the host knows they agree.
    if (!ToneAgreed()) return;
    const double now = NowMs();
    auto& reg = coop::players::Registry::Get();
    void* const player = reg.Local();
    coop::RemotePlayer* const rp = reg.Puppet(kSpeakerSlot);
    void* const emitter = rp ? rp->GetActor() : nullptr;
    const bool here = player && ue_wrap::reflection::IsLive(player) && emitter && ue_wrap::reflection::IsLive(emitter);
    // From the first tick after the tones agree: a spurt that ended while the arm still waited has its tail in the baseline's first readings else.
    const VE::ChannelStatus st = VE::StatusOf(coop::voice::MouthOf(kSpeakerSlot));
    if (g.prevOpen && !st.open) g.closedAtMs = now;
    g.prevOpen = st.open;

    if (g.phase == Phase::Wait) {
        if (!here || !VC::Enabled()) return;
        if (ArmOf() != Arm::Switch && !VC::ThroughGame()) {
            Invalid("voice.through_game is off: this arm measures the engine voice");
            return;
        }
        // The range is the arm's: set for the run (reset at its end), and waited for until the voice module has applied it.
        if (!g.rangeSet) {
            g.rangeSet = true;
            coop::config::SetValue(::coop::config_registry::rows::voice_distance_cm, "1500");
            Info("voice.distance_cm set to %.0f", kRangeCm);
            return;
        }
        if (std::fabs(static_cast<double>(VC::RangeCm()) - kRangeCm) > 0.5) return;
        // These arms measure the distance alone: the walls are off for the session, and waited for as the range is.
        if (!g.wallsOff) {
            g.wallsOff = true;
            if (coop::config::SetForSession(::coop::config_registry::rows::voice_walls, "0") == coop::config::SetResult::Refused)
                Invalid("voice.walls could not be set off for the session");
            return;
        }
        if (VC::Walls()) return;
        g.range = kRangeCm;
        g.analysing = E::StartMasterAnalysis(player);
        if (!g.analysing) {
            Invalid("the master submix's spectral analysis did not start");
            return;
        }
        if (ArmOf() == Arm::Echo && !EchoBegin(player)) return;
        Info("arm %s: the speaker is slot %d, range %.0f cm, reading the master mix at %.0f Hz", ArmName(), kSpeakerSlot, g.range, ToneHz());
        Go(Phase::Plan, now);
        return;
    }
    if (!here) {
        Invalid("the speaker's puppet or the host's own body ended in phase %s", PhaseName(g.phase));
        return;
    }
    if (now - g.phaseMs > kStepBoundMs) {
        Invalid("phase %s did not end within %.0f s", PhaseName(g.phase), kStepBoundMs / 1000.0);
        return;
    }

    float magnitude = 0.f;
    const bool have = E::ReadMasterMagnitude(player, ToneHz(), magnitude);
    const double m = magnitude, readAt = NowMs();
    double dist = 0, dz = 0;
    if (!Distance(player, emitter, dist, dz)) return;

    switch (g.phase) {
    case Phase::Wait:
        return;
    case Phase::Plan: {
        const PlanState s = PlanStep(player, emitter, g.range, g.plan);
        if (s == PlanState::None) Invalid("no bearing from the speaker has a route to a point inside the range and one beyond it");
        else if (s == PlanState::Ready) {
            if (dist <= kStageFraction * g.range) {
                Info("the host stands %.0f cm from the speaker, inside %.0f%% of the range", dist, kStageFraction * 100.0);
                Go(Phase::Baseline, now);
            } else {
                WalkStart(g.plan.in);
                Go(Phase::Stage, now);
            }
        }
        return;
    }
    case Phase::Stage: {
        const int w = WalkState();
        if (w == 2) Invalid("the walk to the point inside the range failed");
        else if (w == 1) Go(Phase::Baseline, now);
        return;
    }
    case Phase::Baseline: {
        if (!have || st.open || AnyOtherOpen() || (g.closedAtMs > 0 && now - g.closedAtMs < kBaselineSettleMs)) return;
        g.baselineReads.push_back(m);
        if (static_cast<int>(g.baselineReads.size()) < kBaselineReads) return;
        g.baseline = *std::max_element(g.baselineReads.begin(), g.baselineReads.end());
        g.spurtId = st.spurtsOpened;
        Info("baseline %.3g over %d reads with no voice open; threshold %.3g", g.baseline, kBaselineReads, ThresholdNear());
        if (ArmOf() == Arm::Camcorder) Go(Phase::Camcorder, now);
        else if (ArmOf() == Arm::Latency) Go(Phase::Await, now);
        else Go(Phase::RefOpen, now);
        return;
    }
    case Phase::Await: {
        if (AdoptNewSpurt(st)) g.adopted = true;
        if (!g.adopted) return;
        if (have && st.open && st.spurtFrames > 0 && m > ThresholdNear()) {
            const double ms = readAt - st.firstFrameMs;
            if (ArmOf() == Arm::Near)
                Pass("a reading of %.3g (threshold %.3g) %.0f ms into the spurt, %llu frames appended", m, ThresholdNear(), ms,
                     static_cast<unsigned long long>(st.spurtFrames));
            else if (ms <= kLatencyBoundMs)
                Pass("first decoded frame to a reading past threshold: %.0f ms (bound %.0f)", ms, kLatencyBoundMs);
            else
                Fail("first decoded frame to a reading past threshold: %.0f ms, over the %.0f ms bound", ms, kLatencyBoundMs);
        } else if (Closed(st)) {
            Fail("the spurt ended with no reading past %.3g (baseline %.3g): %llu frames were appended", ThresholdNear(), g.baseline,
                 static_cast<unsigned long long>(st.spurtFrames));
        }
        return;
    }
    case Phase::RefOpen:
        if (AdoptNewSpurt(st)) {
            g.refReads.clear();
            Go(Phase::RefCollect, now);
        }
        return;
    case Phase::RefCollect: {
        if (have && st.open && st.spurtFrames >= kRefFromFrame && st.spurtFrames <= kRefToFrame) g.refReads.push_back(m);
        if (st.spurtFrames <= kRefToFrame && st.open) return;
        const bool nearArm = ArmOf() == Arm::Near;
        if (g.refReads.size() < kRefMinReads) {
            // Near's claim is that the speaker in range is heard: a spurt in which no frame reached the wave says it is not.
            if (nearArm && st.spurtFrames < kMinFed)
                Fail("the speaker's spurt appended %llu frames to the wave: nothing was played", static_cast<unsigned long long>(st.spurtFrames));
            else
                Invalid("only %zu readings in frames %llu..%llu of the reference spurt", g.refReads.size(),
                        static_cast<unsigned long long>(kRefFromFrame), static_cast<unsigned long long>(kRefToFrame));
            return;
        }
        g.ref = Median(g.refReads);
        g.refDist = dist;
        g.refDz = dz;
        if (g.ref <= (std::max)(kThresholdFactor * g.baseline, kThresholdFloor)) {
            if (nearArm) Fail("the speaker in range reads %.3g with %llu frames appended, not over 4x the baseline %.3g", g.ref,
                              static_cast<unsigned long long>(st.spurtFrames), g.baseline);
            else Invalid("the speaker in range reads %.3g, not over the %.3g threshold: nothing to compare against", g.ref, ThresholdNear());
            return;
        }
        Info("reference %.3g at %.0f cm (%zu reads); silent is under %.3g", g.ref, dist, g.refReads.size(), SilentBelow());
        if (ArmOf() == Arm::Return) {
            WalkStart(g.plan.out);
            Go(Phase::RetOut, now);
        } else if (ArmOf() == Arm::Echo) {
            Go(Phase::EchoTail, now);
        } else {
            Go(Phase::RefClose, now);
        }
        return;
    }
    case Phase::RefClose:
        if (!Closed(st)) return;
        if (ArmOf() == Arm::Near) {
            Info("reference %.3g: near is heard at a reading past %.3g with a frame appended", g.ref, ThresholdNear());
            Go(Phase::Await, now);
        } else if (ArmOf() == Arm::Far) {
            WalkStart(g.plan.out);
            Go(Phase::FarWalk, now);
        } else if (ArmOf() == Arm::Mute) {
            VC::SetSlotVolume(kSpeakerSlot, 0.0f);
            Info("the speaker is muted for me");
            Go(Phase::MuteAwait, now);
        } else {   // switch
            coop::config::SetValue(::coop::config_registry::rows::voice_through_game, "0");
            g.throughSet = true;
            Info("voice.through_game set to 0");
            Go(Phase::SwitchApplied, now);
        }
        return;

    case Phase::FarWalk: {
        const int w = WalkState();
        if (w == 2) Invalid("the walk to the point beyond the range failed");
        else if (w == 1) {
            g.spurtId = st.spurtsOpened;
            g.adopted = false;
            Go(Phase::FarAwait, now);
        }
        return;
    }
    case Phase::FarAwait:
        if (!AdoptNewSpurt(st)) return;
        if (dist < g.range) {
            Invalid("the host stands %.0f cm from the speaker, inside the %.0f cm range", dist, g.range);
            return;
        }
        Info("beyond the range at %.0f cm of %.0f: watching a spurt", dist, g.range);
        g.farReads.clear();
        Go(Phase::FarWatch, now);
        return;
    case Phase::FarWatch:
        // Only readings taken while the wave holds appended frames judge the voice: before the first append (the 100 ms prime) the mix
        // holds none of it. A reading over half the reference is the voice heard at once; the rest is judged by the spurt's median, which
        // the game's own 3 kHz bursts do not move.
        if (have && st.open && st.spurtFrames > 0) {
            g.farReads.push_back(m);
            if (m > kHeardShare * g.ref)
                Fail("a reading of %.3g beyond the range (%.0f cm of %.0f), over half the reference %.3g (%llu frames appended, component %s)", m,
                     dist, g.range, g.ref, static_cast<unsigned long long>(st.spurtFrames), st.componentAlive ? "alive" : "gone");
        } else if (Closed(st)) {
            const double med = Median(g.farReads);
            if (st.spurtFrames < kMinFed) Invalid("only %llu frames were appended in the spurt: nothing was played to be silent",
                                                  static_cast<unsigned long long>(st.spurtFrames));
            else if (med > SilentBelow()) Fail("the median reading of %zu beyond the range (%.0f cm of %.0f) is %.3g, over the silent limit %.3g (reference %.3g)",
                                               g.farReads.size(), dist, g.range, med, SilentBelow(), g.ref);
            else Pass("%llu frames appended; the median reading of %zu beyond the range is %.3g, under %.3g (%.0f cm of %.0f; reference %.3g)",
                      static_cast<unsigned long long>(st.spurtFrames), g.farReads.size(), med, SilentBelow(), dist, g.range, g.ref);
        }
        return;

    case Phase::RetOut: {
        const int w = WalkState();
        if (w == 2) Invalid("the walk to the point beyond the range failed");
        else if (w == 1) {
            g.settleReads = 0;
            Go(Phase::RetSettle, now);
        }
        return;
    }
    case Phase::RetSettle:
        if (!st.open || st.spurtFrames < kSettleFrames) {
            g.settleReads = 0;
            return;
        }
        if (dist < g.range) {
            Invalid("the host stands %.0f cm from the speaker, inside the %.0f cm range", dist, g.range);
            return;
        }
        if (!have) return;
        if (m > SilentBelow()) {
            Invalid("a reading of %.3g beyond the range, over the silent limit %.3g: the voice was not at its floor", m, SilentBelow());
            return;
        }
        if (++g.settleReads < static_cast<int>(kSettleReads)) return;
        g.retSpurt = st.spurtsOpened;
        WalkStart(g.plan.in);
        g.clockMs = 0;
        Info("silent beyond the range (%.0f cm, gain %.4f); walking back in during spurt %u", dist, st.gain, g.retSpurt);
        Go(Phase::RetIn, now);
        return;
    case Phase::RetIn: {
        const bool walls = VC::Walls();
        const double gRef = coop::voice::DistanceGain(static_cast<float>(g.refDist), static_cast<float>(g.refDz), static_cast<float>(g.range), false, walls);
        const double gNow = coop::voice::DistanceGain(static_cast<float>(dist), static_cast<float>(dz), static_cast<float>(g.range), false, walls);
        if (gRef <= 0.0) {
            Invalid("our gain at the reference distance %.0f cm is zero", g.refDist);
            return;
        }
        const double expected = g.ref * gNow / gRef;
        if (!st.open || st.spurtsOpened != g.retSpurt) {
            if (g.clockMs > 0) Fail("the spurt ended before the voice was heard again (expected %.3g)", expected);
            else Invalid("the spurt ended before the walk back crossed into hearing range");
            return;
        }
        if (g.clockMs == 0 && expected >= kShouldFactor * g.baseline) {
            g.clockMs = now;
            Info("the expected reading %.3g crossed %.1fx the baseline at %.0f cm: heard within %.0f ms is the claim", expected, kShouldFactor, dist,
                 kHeardBoundMs);
        }
        if (g.clockMs > 0) {
            if (have && m >= kHeardShare * expected && m > kHeardBaselineFactor * g.baseline) {
                const double ms = readAt - g.clockMs;
                if (ms <= kHeardBoundMs) Pass("heard again %.0f ms after the crossing (read %.3g, expected %.3g, gain set %.4f, component %s)", ms, m, expected, st.gain, st.componentAlive ? "alive" : "gone");
                else Fail("heard again %.0f ms after the crossing, over the %.0f ms bound (read %.3g, expected %.3g)", ms, kHeardBoundMs, m, expected);
            } else if (now - g.clockMs > kHeardBoundMs) {
                Fail("not heard within %.0f ms of the crossing: read %.3g, expected %.3g, gain set %.4f, component %s", kHeardBoundMs, m, expected, st.gain,
                     st.componentAlive ? "alive" : "gone");
            }
        }
        if (WalkState() == 2 && g.clockMs == 0) Invalid("the walk back inside failed before the voice came into hearing range");
        return;
    }

    case Phase::MuteAwait:
        if (AdoptNewSpurt(st)) Go(Phase::MuteWatch, now);
        return;
    case Phase::MuteWatch:
        if (have && st.open && m > SilentBelow()) {
            Fail("a reading of %.3g with the speaker muted for me, over the silent limit %.3g", m, SilentBelow());
        } else if (!st.open) {
            Invalid("the muted spurt ended after %llu frames, before the unmute at frame %llu", static_cast<unsigned long long>(st.spurtFrames),
                    static_cast<unsigned long long>(kMuteFrame));
        } else if (st.spurtFrames >= kMuteFrame) {
            VC::SetSlotVolume(kSpeakerSlot, 1.0f);
            g.clockMs = now;
            Info("unmuted at frame %llu of the spurt", static_cast<unsigned long long>(st.spurtFrames));
            Go(Phase::MuteHeard, now);
        }
        return;
    case Phase::MuteHeard: {
        const double heard = (std::max)(kThresholdFactor * g.baseline, kHeardShare * g.ref);
        if (have && st.open && m > heard) {
            const double ms = readAt - g.clockMs;
            if (ms <= kHeardBoundMs) Pass("heard %.0f ms after the unmute (read %.3g, heard is over %.3g)", ms, m, heard);
            else Fail("heard %.0f ms after the unmute, over the %.0f ms bound", ms, kHeardBoundMs);
        } else if (now - g.clockMs > kHeardBoundMs || !st.open) {
            Fail("not heard within %.0f ms of the unmute: read %.3g, heard is over %.3g, gain set %.4f", kHeardBoundMs, m, heard, st.gain);
        }
        return;
    }

    case Phase::SwitchApplied:
        if (VC::ThroughGame()) return;
        g.engineOpened = st.spurtsOpened;
        g.talkingSeen = false;
        g.talkingReads = 0;
        Info("the output switched off: the engine voice has opened %u spurts so far", g.engineOpened);
        Go(Phase::SwitchAwait, now);
        return;
    case Phase::SwitchAwait:
        if (VC::PeerVoiceStateFor(kSpeakerSlot).talking) Go(Phase::SwitchWatch, now);
        return;
    case Phase::SwitchWatch: {
        const bool talking = VC::PeerVoiceStateFor(kSpeakerSlot).talking;
        if (st.spurtsOpened != g.engineOpened || st.open) {
            Fail("an engine voice opened (%u spurts, was %u) with voice.through_game off", st.spurtsOpened, g.engineOpened);
            return;
        }
        if (talking && have) {
            ++g.talkingReads;
            if (m > SilentBelow()) {
                Fail("the master mix holds the tone (%.3g, silent is under %.3g) while the speaker is heard talking and the output is off", m, SilentBelow());
                return;
            }
        }
        if (!talking && g.talkingReads > 0) {
            if (g.talkingReads >= kTalkingReads) Pass("the speaker talked through %d readings, the master mix stayed under %.3g and no engine voice opened", g.talkingReads, SilentBelow());
            else Invalid("the speaker was heard talking through only %d readings", g.talkingReads);
        }
        return;
    }

    case Phase::EchoTail:
        if (EchoStep(player, have, m, g.ref, readAt) != Echo::Again) return;
        g.spurtId = st.spurtsOpened + 1;   // the next spurt lets the effect settle, the one after it is measured
        Go(Phase::RefOpen, now);
        return;

    case Phase::Camcorder: {
        const bool opened = AdoptNewSpurt(st);
        CamcorderStep(player, opened, session.RadioRelayState().Dropped());
        return;
    }
    }
}

}  // namespace coop::dev::voice_engine_drill::detail
