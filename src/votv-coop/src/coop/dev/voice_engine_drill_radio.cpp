// coop/dev/voice_engine_drill_radio.cpp -- the voice engine drill's radio arms; see coop/dev/voice_engine_drill.h.
// Every arm has one shape: the listener says `voice-drill: go arm=<arm>` and sends the speaker a go marker (coop/dev/drill_marker); the
// speaker sends exactly kRadioBurst frames and the stop marker, then says `voice-drill: burst sent arm=<arm>`. The judge counts the
// speaker's frames from the go, by mode (voice_playback's counts, and with voice.through_game on the engine voice's), and decides at the
// stop marker or the first wrong frame, never on a clock: a bound only says INVALID.
//   radio, radio_far (the host beyond voice.distance_cm): 50 radio frames in one 2D spurt, none positional.
//                 radio (engine path) then bursts again with the speaker muted for me: PASS at gain <= 0.002; red voice_radio_ignores_mute.
//   radio_jam     the host fires ventKnocker and waits for the game's count to rise: nothing plays, and the host dropped 50.
//   jam_ends      after a jam the host runs the console's `debug scrape` (it zeroes the count without setEvent), waits for 0, then the radio verdict.
//   jam_proximity jammed; a positional burst: 50 frames in an attached spurt.
//   host_radio    the HOST speaks on the radio in a jam and the first client alone judges, one verdict: none of it played by the host's stop.
// Reds: voice_radio_flag_off (radio, radio_far FAIL on the first frame), voice_radio_jam_off (radio_jam, host_radio), voice_jam_edge_off
// (jam_ends, at the stop), voice_jam_drops_all (jam_proximity, at the stop).
// The arms of a player's own jam, jam_notice and radio_away, are voice_engine_drill_jam.cpp's.

#include "voice_engine_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/event_trigger.h"
#include "coop/interactables/sat_console_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/voice_engine_play.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/active_events.h"

#include <cmath>
#include <cstring>

namespace coop::dev::voice_engine_drill::detail {
namespace {

namespace AE = ue_wrap::active_events;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace SC = ue_wrap::sat_console;
namespace VC = coop::voice_chat;
namespace VE = coop::voice::engine_play;

constexpr DM::Tag   kTag = DM::Tag::kVoiceRadio;
constexpr uint32_t  kReady = 1;                 // the peer that is not the listener: its voice is on and its arm is armed
constexpr uint32_t  kGo = 2;                    // the listener: send the burst
constexpr double    kRangeCm = 1500.0;          // the voice range radio_far sets on the host
constexpr double    kStepBoundMs = 300000.0;    // a phase that has not ended in this long says INVALID
constexpr float     kHeardGainMin = 0.1f;       // radio_far: the 2D gain is the volumes' alone, nowhere near the distance gain's floor
constexpr float     kMutedGainMax = 0.002f;     // a muted speaker plays at the volume floor (0.001), never above

enum class Phase : int { Wait, Plan, Stage, Fire, Jam, Scrape, Unjam, Go, Judge, Burst, Done };
const char* PhaseName(Phase p) {
    static const char* const names[] = {"Wait", "Plan", "Stage", "Fire", "Jam", "Scrape", "Unjam", "Go", "Judge", "Burst", "Done"};
    return names[static_cast<int>(p)];
}

// What the judge counted at the go.
struct Base {
    coop::voice::ChannelCounts counts;
    VE::ChannelStatus status;
    uint32_t dropped = 0;
    bool engine = false;   // voice.through_game was on: the engine voice's counts judge too
};

struct State {
    bool inited = false;
    Phase phase = Phase::Wait;
    double phaseMs = 0;
    uint32_t base = 0;         // the marker count when the arm began
    bool rangeSet = false;
    bool fired = false, scraped = false;
    coop::voice::ChannelCounts seen;   // the client judge's last logged counts
    uint64_t refusedBase = 0;  // the SAT lane's host refusals when the console line was typed
    bool muteLeg = false;      // radio: the second burst, with the speaker muted for me, is running
    bool volumeSet = false;    // the speaker's volume is the arm's, to be reset
    Plan plan;
    Base at;
};
State g;

bool HostArm() { return ArmOf() == Arm::HostRadio; }

void Go(Phase p, double now) {
    g.phase = p;
    g.phaseMs = now;
    Info("radio phase %s", PhaseName(p));
}

}  // namespace

int32_t GameCount() {
    int32_t n = 0;
    return AE::EnsureResolved() && AE::ReadCount(n) ? n : -1;
}

bool FireKnocker() {
    bool ok = false;
    for (const auto& ev : coop::dev::event_trigger::Events())
        if (std::strcmp(ev.name, "ventKnocker") == 0) ok = coop::dev::event_trigger::Trigger(ev);
    Info("the host: the ventKnocker event fired (ok=%d)", ok ? 1 : 0);
    return ok;
}

bool RunScrape() {
    if (!SC::EnsureResolved()) return false;
    void* const term = SC::LocalTerminal();
    return term && SC::RunCommand(term, L"debug scrape");   // the game's debug row; the lane accepts only this form (sat_console_table)
}

namespace {

// What the judge reads at the go, to subtract from every later reading.
Base Snapshot(coop::net::Session& session, int slot) {
    Base b;
    b.counts = VC::DrillCountsOf(slot);
    b.status = VE::StatusOf(coop::voice::MouthOf(slot));
    b.dropped = session.RadioRelayState().Dropped();
    b.engine = VC::ThroughGame();
    return b;
}

// The jam arms need the host's own count: the host fires and waits for it on the game's own value, not on the session's copy, so that a red
// which spoils the copy still reaches a verdict.
bool JamArm() {
    const Arm a = ArmOf();
    return a == Arm::RadioJam || a == Arm::JamEnds || a == Arm::JamProximity || a == Arm::HostRadio;
}

// One tick of the judge, for the speaker `slot`'s frames since `b`. hostSide: this peer is the host, which also counts its own drops.
void JudgeTick(coop::net::Session& session, int slot, const Base& b, bool hostSide) {
    const coop::voice::ChannelCounts c = VC::DrillCountsOf(slot);
    const uint64_t radio = c.radioFrames - b.counts.radioFrames;
    const uint64_t other = c.otherFrames - b.counts.otherFrames;
    const uint64_t stops = c.stops - b.counts.stops;
    const VE::ChannelStatus st = VE::StatusOf(coop::voice::MouthOf(slot));
    const uint64_t radioApp = st.radioFrames - b.status.radioFrames;
    const uint64_t positionalApp = (st.framesAppended - b.status.framesAppended) - radioApp;
    const uint32_t drops = session.RadioRelayState().Dropped() - b.dropped;
    const uint32_t spurts = st.spurtsOpened - b.status.spurtsOpened;
    const unsigned long long burst = kRadioBurst;
    const Arm arm = ArmOf();

    if (arm == Arm::RadioJam || arm == Arm::HostRadio) {
        if (radio > 0 || other > 0) {
            Fail("a frame of the speaker came through the jam: %llu radio, %llu other (the jam dropped %u)",
                 static_cast<unsigned long long>(radio), static_cast<unsigned long long>(other), drops);
            return;
        }
        if (stops < 1) return;
        if (!hostSide) {
            Pass("the host's burst ended with no radio frame of it played here");
        } else if (drops != static_cast<uint32_t>(kRadioBurst)) {
            Fail("the stop marker came, nothing played, and the host dropped %u of the %llu frames sent", drops, burst);
        } else {
            Pass("the burst's stop marker came with nothing played; the host dropped %u of %llu frames", drops, burst);
        }
        return;
    }
    if (arm == Arm::JamProximity) {
        if (radio > 0) {
            Fail("a positional burst came as radio (%llu radio frames)", static_cast<unsigned long long>(radio));
            return;
        }
        if (stops < 1) return;
        const bool engineOk = !b.engine || (st.attached && !st.radioSpurt && positionalApp == burst && radioApp == 0);
        if (other == burst && engineOk) {
            Pass("%llu positional frames came through the jam%s (the host dropped %u)", static_cast<unsigned long long>(other),
                 b.engine ? ", in an attached spurt" : " (the mixer path)", drops);
        } else {
            Fail("the stop marker came with %llu of %llu positional frames played (engine: %llu appended positional, %llu as radio, attached %d)",
                 static_cast<unsigned long long>(other), burst, static_cast<unsigned long long>(positionalApp),
                 static_cast<unsigned long long>(radioApp), st.attached ? 1 : 0);
        }
        return;
    }
    // radio, radio_far, jam_ends: the burst plays as radio.
    if (other > 0 || (b.engine && positionalApp > 0)) {
        Fail("a frame of the radio burst did not play as radio: %llu decoded positional, %llu appended positional, %llu as radio",
             static_cast<unsigned long long>(other), static_cast<unsigned long long>(positionalApp), static_cast<unsigned long long>(radioApp));
        return;
    }
    if (stops < 1) return;
    const bool engineOk = !b.engine || (radioApp == burst && !st.attached && st.radioSpurt && spurts == 1 &&
                                        (arm != Arm::RadioFar || st.gain >= kHeardGainMin));
    if (radio == burst && engineOk) {
        // The radio arm's second leg: the same burst with the speaker muted for me must play at the volume floor, so the 2D gain really
        // multiplies the per-player volume. Only the engine voice shows a gain, so the mixer path ends at the first leg.
        if (arm == Arm::Radio && b.engine) {
            if (!g.muteLeg) {
                g.muteLeg = g.volumeSet = true;
                VC::SetSlotVolume(slot, 0.0f);
                Info("leg 1 passed: %llu radio frames; the speaker is muted for me, second burst", static_cast<unsigned long long>(radio));
                Go(Phase::Go, NowMs());
            } else if (st.gain <= kMutedGainMax) {
                Pass("a radio burst of %llu frames, and the same muted for me at gain %.4f (floor %.4f)", static_cast<unsigned long long>(radio),
                     st.gain, kMutedGainMax);
            } else {
                Fail("the speaker muted for me was heard on the radio: %llu frames at gain %.4f, over the floor %.4f",
                     static_cast<unsigned long long>(radio), st.gain, kMutedGainMax);
            }
            return;
        }
        Pass("%llu radio frames played%s (the host dropped %u)", static_cast<unsigned long long>(radio),
             b.engine ? " in one 2D spurt" : " (the mixer path)", drops);
    } else {
        Fail("the stop marker came with %llu of %llu radio frames played (engine: %llu appended as radio, %u spurts, attached %d, gain %.3f; the host "
             "dropped %u)", static_cast<unsigned long long>(radio), burst, static_cast<unsigned long long>(radioApp), spurts, st.attached ? 1 : 0,
             st.gain, drops);
    }
}

bool Distance(void* player, void* emitter, double& dist) {
    ue_wrap::FVector a{}, b{};
    if (!E::TryGetActorLocation(player, a) || !E::TryGetActorLocation(emitter, b)) return false;
    dist = std::sqrt(static_cast<double>(b.X - a.X) * (b.X - a.X) + static_cast<double>(b.Y - a.Y) * (b.Y - a.Y) +
                     static_cast<double>(b.Z - a.Z) * (b.Z - a.Z));
    return true;
}

void SayGo(coop::net::Session& session) {
    UE_LOGI("voice-drill: go arm=%s", ArmName());
    DM::Send(session, kTag, kGo);
}

// The speaker's side of every arm: ready, then a burst on each go, then `burst sent`. Runs on the host in host_radio, on the first
// client in the others.
struct Speaker {
    int state = 0;   // 0 not ready, 1 ready and waiting for the go, 2 bursting, 3 done
    uint32_t goBase = 0;
};
Speaker sp;

void SpeakerStart(coop::net::Session& session, bool tellHost) {
    if (sp.state != 0 || !VC::Enabled()) return;
    sp.goBase = DM::Count(kTag);
    sp.state = 1;
    UE_LOGI("voice-drill: ready arm=%s slot=%u", ArmName(), static_cast<unsigned>(coop::players::Registry::Get().LocalPeerId()));
    if (tellHost) DM::Send(session, kTag, kReady);
}

// The burst runs on the go (the host's own, in host_radio, passes `goNow`).
void SpeakerTick(bool goNow) {
    // State 3 (a burst sent) waits for a further go: the radio arm's mute leg sends a second burst.
    if ((sp.state == 1 || sp.state == 3) && (goNow || DM::Count(kTag) > sp.goBase)) {
        sp.goBase = DM::Count(kTag);
        const bool radio = ArmOf() != Arm::JamProximity;
        VC::DrillBurst(kRadioBurst, radio ? coop::voice::Burst::Radio : coop::voice::Burst::Talk);
        UE_LOGI("voice-drill: burst started arm=%s frames=%d radio=%d", ArmName(), kRadioBurst, radio ? 1 : 0);
        sp.state = 2;
    } else if (sp.state == 2 && VC::DrillBurstIdle()) {
        UE_LOGI("voice-drill: burst sent arm=%s", ArmName());
        sp.state = 3;
    }
}

// The listener on the host: radio, radio_far, radio_jam, jam_ends, jam_proximity.
void ListenHostTick(coop::net::Session& session) {
    const double now = NowMs();
    auto& reg = coop::players::Registry::Get();
    void* const player = reg.Local();
    coop::RemotePlayer* const rp = reg.Puppet(kSpeakerSlot);
    void* const emitter = rp ? rp->GetActor() : nullptr;
    const Arm arm = ArmOf();
    if (g.phase != Phase::Wait && now - g.phaseMs > kStepBoundMs) {
        Invalid("radio phase %s did not end within %.0f s", PhaseName(g.phase), kStepBoundMs / 1000.0);
        return;
    }
    switch (g.phase) {
    case Phase::Wait: {
        if (!VC::Enabled() || !player || !emitter || !ue_wrap::reflection::IsLive(emitter)) return;
        if (DM::Count(kTag) <= g.base) return;   // the speaker's ready marker
        if (!session.IsSlotWorldReady(kSpeakerSlot)) return;   // the host's sends skip a slot until its world-ready lands
        if (arm == Arm::RadioFar) {
            if (!g.rangeSet) {
                g.rangeSet = true;
                coop::config::SetValue(::coop::config_registry::rows::voice_distance_cm, "1500");
                Info("voice.distance_cm set to %.0f", kRangeCm);
                return;
            }
            if (std::fabs(static_cast<double>(VC::RangeCm()) - kRangeCm) > 0.5) return;
            Go(Phase::Plan, now);
        } else if (JamArm()) {
            Go(Phase::Fire, now);
        } else {
            Go(Phase::Go, now);
        }
        return;
    }
    case Phase::Plan: {
        if (!player || !emitter) return;
        const PlanState s = PlanStep(player, emitter, kRangeCm, g.plan);
        if (s == PlanState::None) Invalid("no bearing from the speaker has a route to a point inside the range and one beyond it");
        else if (s == PlanState::Ready) {
            WalkStart(g.plan.out);
            Go(Phase::Stage, now);
        }
        return;
    }
    case Phase::Stage: {
        const int w = WalkState();
        if (w == 2) {
            Invalid("the walk to the point beyond the range failed");
            return;
        }
        if (w != 1) return;
        double dist = 0;
        if (!player || !emitter || !Distance(player, emitter, dist)) return;
        if (dist < kRangeCm) {
            Invalid("the host stands %.0f cm from the speaker, inside the %.0f cm range", dist, kRangeCm);
            return;
        }
        Info("beyond the range at %.0f cm of %.0f", dist, kRangeCm);
        Go(Phase::Go, now);
        return;
    }
    case Phase::Fire:
        if (!g.fired) g.fired = FireKnocker();
        if (g.fired) Go(Phase::Jam, now);
        return;
    case Phase::Jam: {
        if (GameCount() <= 0) return;
        Info("the game's count is %d, the session's copy %d", GameCount(), session.RadioRelayState().Count());
        Go(arm == Arm::JamEnds ? Phase::Scrape : Phase::Go, now);
        return;
    }
    case Phase::Scrape:
        if (!g.scraped) {
            g.refusedBase = coop::sat_console_sync::LaneCounts().hostRefused;
            g.scraped = RunScrape();
        }
        if (g.scraped) Go(Phase::Unjam, now);
        return;
    case Phase::Unjam:
        // The lane answers a line it will not run with a refusal, counted: the console said no, which is the end of this arm.
        if (coop::sat_console_sync::LaneCounts().hostRefused > g.refusedBase) {
            Fail("the host's console refused `debug scrape` (%llu refusals), so the count was never zeroed",
                 static_cast<unsigned long long>(coop::sat_console_sync::LaneCounts().hostRefused - g.refusedBase));
            return;
        }
        if (GameCount() != 0) return;
        Info("the game's count reads 0 after scrape, the session's copy %d", session.RadioRelayState().Count());
        Go(Phase::Go, now);
        return;
    case Phase::Go:
        g.at = Snapshot(session, kSpeakerSlot);
        SayGo(session);
        Go(Phase::Judge, now);
        return;
    case Phase::Judge:
        JudgeTick(session, kSpeakerSlot, g.at, true);
        return;
    default:
        return;
    }
}

// host_radio, the HOST: the speaker, in a jam it makes itself. It says no verdict.
void HostSpeakTick(coop::net::Session& session) {
    const double now = NowMs();
    if (g.phase != Phase::Wait && g.phase != Phase::Done && now - g.phaseMs > kStepBoundMs) {
        Invalid("radio phase %s did not end within %.0f s", PhaseName(g.phase), kStepBoundMs / 1000.0);
        return;
    }
    switch (g.phase) {
    case Phase::Wait:
        SpeakerStart(session, false);
        // The judge's ready marker, and its slot's world-ready: SendVoiceFrame skips a slot before it, so a burst sent earlier reaches no one
        // (the stop marker with it), and the judge would wait for a stop that was never sent to it.
        if (sp.state == 1 && DM::Count(kTag) > g.base && session.IsSlotWorldReady(kSpeakerSlot)) Go(Phase::Fire, now);
        return;
    case Phase::Fire:
        if (!g.fired) g.fired = FireKnocker();
        if (g.fired) Go(Phase::Jam, now);
        return;
    case Phase::Jam:
        if (GameCount() <= 0) return;
        Info("the game's count is %d, the session's copy %d", GameCount(), session.RadioRelayState().Count());
        Go(Phase::Go, now);
        return;
    case Phase::Go:
        SayGo(session);
        SpeakerTick(true);
        Go(Phase::Burst, now);
        return;
    case Phase::Burst:
        SpeakerTick(false);
        if (sp.state == 3) Go(Phase::Done, now);
        return;
    default:
        return;
    }
}

}  // namespace

// The door of the markers opens, and the count the arm's own markers are told from is taken, before the session is up: a ready marker
// that arrived before the host's first tick would otherwise be dropped at the door or counted as the base.
void RadioInit() {
    if (g.inited) return;
    g.inited = true;
    DM::Enable();
    g.base = DM::Count(kTag);
    if (IsOwnJamArm()) JamInit();
}

// The host's tick of a radio arm.
void RadioHostTick(coop::net::Session& session) {
    static bool sRuleOff = false;   // nobody in a drill carries a walkie-talkie
    if (!sRuleOff) {
        sRuleOff = true;
        coop::config::SetForSession(coop::config_registry::rows::voice_radio_walkie, "0");
    }
    if (IsOwnJamArm()) JamHostTick(session);
    else if (HostArm()) HostSpeakTick(session);
    else ListenHostTick(session);
}

// The first client's tick of a radio arm: the speaker, or in host_radio the judge, which says the one verdict. In
// radio_away every client ticks it.
void RadioClientTick(coop::net::Session& session) {
    if (IsOwnJamArm()) return JamClientTick(session);
    const double now = NowMs();
    if (!HostArm()) {
        SpeakerStart(session, true);
        SpeakerTick(false);
        return;
    }
    if (g.phase == Phase::Wait) {
        if (!VC::Enabled()) return;
        // Armed: the host speaks only after it has this marker and its jam is up, so a radio frame of its at any time since is a leak, and the
        // first stop marker since is the end of its burst. The host's go is its own line; this judge needs no clock from it.
        g.at = Snapshot(session, 0);
        DM::Send(session, kTag, kReady);
        UE_LOGI("voice-drill: ready arm=%s slot=%u", ArmName(), static_cast<unsigned>(coop::players::Registry::Get().LocalPeerId()));
        Go(Phase::Judge, now);
        return;
    }
    if (g.phase != Phase::Judge) return;
    // The judge's own view, said on every change: what it has counted of the host's voice since it armed.
    const coop::voice::ChannelCounts c = VC::DrillCountsOf(0);
    if (c.radioFrames != g.seen.radioFrames || c.otherFrames != g.seen.otherFrames || c.stops != g.seen.stops) {
        g.seen = c;
        Info("the host's voice here since the arm: %llu radio frames, %llu other, %llu stop markers",
             static_cast<unsigned long long>(c.radioFrames - g.at.counts.radioFrames),
             static_cast<unsigned long long>(c.otherFrames - g.at.counts.otherFrames),
             static_cast<unsigned long long>(c.stops - g.at.counts.stops));
    }
    if (now - g.phaseMs > kStepBoundMs) {
        Invalid("no stop marker of the host's burst reached this judge within %.0f s", kStepBoundMs / 1000.0);
        return;
    }
    JudgeTick(session, 0, g.at, false);
}

void RadioRestore() {
    if (g.rangeSet) coop::config::ResetValue(::coop::config_registry::rows::voice_distance_cm);
    if (g.volumeSet) VC::SetSlotVolume(kSpeakerSlot, 1.0f);
    g.rangeSet = g.volumeSet = false;
}

void RadioReset() {
    RadioRestore();
    g = State{};
    sp = Speaker{};
    JamReset();
}

}  // namespace coop::dev::voice_engine_drill::detail
