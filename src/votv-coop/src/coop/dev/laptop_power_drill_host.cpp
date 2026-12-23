// coop/dev/laptop_power_drill_host.cpp -- the host's half of coop/dev/laptop_power_drill: the walk arm, the judge,
// and the means every arm's steps are made of. A step acts, waits until its own computer rests, asks the client for
// its own where one is in the session, and judges; nothing is read before the step's act was made or answered.

#include "laptop_power_drill_host.h"

#include "coop/interactables/device_occupancy.h"
#include "coop/interactables/laptop_power_intent.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/devices/power_control.h"

#include <windows.h>

#include <cstdio>

namespace coop::dev::laptop_power_drill::detail::host {
namespace {

namespace LP = coop::laptop_power;
namespace PI = coop::laptop_power_intent;
namespace DO = coop::device_occupancy;
namespace L  = ue_wrap::laptop;
namespace PC = ue_wrap::power_control;
namespace RV = coop::rig_verdict;

constexpr const wchar_t* kClaimKey = L"laptop";
constexpr int      kLightBit = 4;       // the panel's light breaker
constexpr uint64_t kBoundMs  = 60000;   // a failure bound, never a wait: it only says INVALID
constexpr uint32_t kClaimKeepMs = 120000;

Run          g_run;
bool         g_leftSeen = false;  // the session's end for the last client has run
DO::LaneId   g_lane = DO::kNoLane;

// ---- the walk arm's steps ----------------------------------------------------------------------------------

enum class Step : uint8_t {
    WaitClient, Walk, Rest, ClientPower, HostPower, BothPress, RefusedPress, DenyHeld, Hit, Blackout, Zombie,
    LeaveMid, HostAlone, Done
};
enum class Stage : uint8_t { Act, Settle, Report };

// `expect`: the isOpened both rest on, -1 the host's own; `armed`: chains the host starts in the step, -1 any.
struct Spec {
    const char* name;
    int  expect;
    int  armed;
    bool askClient;
};
const Spec& SpecOf(Step s) {
    static constexpr Spec kRest{"rest-off", 0, -1, true};
    static constexpr Spec kClientPower{"client-power", 1, 1, true};
    static constexpr Spec kHostPower{"host-power", 0, 1, true};
    static constexpr Spec kBothPress{"both-press", 1, 1, true};
    static constexpr Spec kRefused{"refused-press", 0, 1, true};
    static constexpr Spec kDeny{"deny-held", 0, 0, true};
    static constexpr Spec kHit{"hit", 1, 1, true};
    static constexpr Spec kBlackout{"blackout-short", 1, 2, true};
    static constexpr Spec kZombie{"zombie-press", -1, 2, true};
    static constexpr Spec kLeave{"leave-mid", 1, 1, false};
    static constexpr Spec kAlone{"host-alone", 1, 2, false};
    switch (s) {
    case Step::ClientPower:  return kClientPower;
    case Step::HostPower:    return kHostPower;
    case Step::BothPress:    return kBothPress;
    case Step::RefusedPress: return kRefused;
    case Step::DenyHeld:     return kDeny;
    case Step::Hit:          return kHit;
    case Step::Blackout:     return kBlackout;
    case Step::Zombie:       return kZombie;
    case Step::LeaveMid:     return kLeave;
    case Step::HostAlone:    return kAlone;
    default:                 return kRest;
    }
}

Step  g_step = Step::WaitClient;
Stage g_stage = Stage::Act;
int   g_phase = 0;            // within a step's act
bool  g_aloneFirst = false;   // host-alone: what the first press left

void Go(Step s) {
    g_step = s;
    g_stage = Stage::Act;
    g_phase = 0;
    NewStep();
    if (s != Step::Walk && s != Step::Done) UE_LOGI("pc-power-drill: step: %s", SpecOf(s).name);
}

bool LightOn(bool& on) {
    uint8_t mask = 0;
    if (!PC::EnsureResolved() || !PC::ReadPress(PC::Panel(), mask)) return false;
    on = (mask & (1u << kLightBit)) != 0;
    return true;
}

uint64_t RefusedNow() {
    const PI::Counts c = PI::CountsNow();
    return c.badValue + c.queueFull + c.claimed + c.outOfReach + c.noComputer + c.noChain;
}
uint64_t ServedNow() {
    const PI::Counts c = PI::CountsNow();
    return c.performed + c.unchanged + RefusedNow();
}

// The client's press, asked once: true once it said it pressed and every request behind that word is served.
bool ClientPressed(coop::net::Session& s) {
    const uint32_t step = static_cast<uint32_t>(g_step);
    if (g_phase == 0) {
        SendWord(s, Word::Press, step);
        g_phase = 1;
        return false;
    }
    return g_run.pressedStep == step && Answered();
}

// ---- the acts ----------------------------------------------------------------------------------------------
// Each is called once a tick until it returns true: the step's event was made, or the client's answered.

bool ActDeny(coop::net::Session& s) {
    if (g_phase == 0) {
        uint8_t holder = 0xFF;
        if (g_lane == DO::kNoLane ||
            DO::Claim(kClaimKey, DO::LaneDriver(g_lane), &holder) != DO::ClaimResult::Granted) {
            Finish(RV::Outcome::Invalid, "deny-held: the host could not hold the computer (holder %u)",
                   static_cast<unsigned>(holder));
            return false;
        }
    }
    return ClientPressed(s);
}

bool ActHit(const LP::View& v) {
    if (g_phase == 0) {
        if (Press(kPowerAction)) g_phase = 1;
        return false;
    }
    if (!v.tracker.SecondPending() || v.tracker.FirstPending()) return false;  // the second delay has not begun
    g_run.sawUnknownTarget = false;
    if (!ue_wrap::component_calls::CallParamlessNamed(L::Instance(), L"pcHit")) {
        Finish(RV::Outcome::Invalid, "hit: the computer's pcHit could not be called");
        return false;
    }
    UE_LOGI("pc-power-drill: host hit the computer in the second delay");
    return true;
}

bool ActBlackout(const LP::View& v) {
    switch (g_phase) {
    case 0:  // off first
        if (Press(kPowerAction)) g_phase = 1;
        return false;
    case 1:
        if (!Settled(v)) return false;
        if (!Press(kPowerAction)) return false;
        if (!LP::Read().tracker.FirstPending()) {
            Finish(RV::Outcome::Invalid, "blackout-short: the first delay was not pending after the press on");
            return false;
        }
        if (Flip(false)) g_phase = 2;
        return false;
    case 2:
        if (v.power.powered) return false;
        if (!v.tracker.FirstPending()) {
            Finish(RV::Outcome::Invalid, "blackout-short: the first delay ended before the computer lost power");
            return false;
        }
        if (Flip(true)) g_phase = 3;
        return false;
    default:
        return v.power.powered;
    }
}

bool ActZombie(const LP::View& v) {
    switch (g_phase) {
    case 0:  // off
        if (Press(kPowerAction)) g_phase = 1;
        return false;
    case 1:
        if (!v.tracker.SecondPending() || v.tracker.FirstPending()) return false;
        if (Flip(false)) g_phase = 2;
        return false;
    case 2:
        if (v.power.powered) return false;
        if (!v.tracker.SecondPending()) {
            Finish(RV::Outcome::Invalid, "zombie-press: the second delay ended before the computer lost power");
            return false;
        }
        if (Flip(true)) g_phase = 3;
        return false;
    default:
        return v.power.powered && Press(kPowerAction);
    }
}

bool ActLeave(coop::net::Session& s, const LP::View& v) {
    switch (g_phase) {
    case 0:  // from off; the press that puts it there is not the step's
        g_phase = 2;
        if (v.power.isOpened && Press(kPowerAction)) g_phase = 1;
        return false;
    case 1:
        if (Settled(v)) g_phase = 2;
        return false;
    case 2:
        if (v.power.isOpened) {
            Finish(RV::Outcome::Invalid, "leave-mid: the host's computer did not come to rest off");
            return false;
        }
        g_run.base.armed = v.counts.armed;
        g_run.hostStarted = g_run.clientStarted = false;
        if (!Press(kPowerAction)) return false;
        g_run.leaveAsked = true;
        g_leftSeen = false;  // host-alone waits for the end of THIS session
        SendWord(s, Word::Leave, 0);
        g_phase = 3;
        return false;
    default:
        if (s.HasPeerConn(1)) return false;
        if (!v.tracker.InFlight()) {
            Finish(RV::Outcome::Invalid, "leave-mid: the client left after the host's boot had ended");
            return false;
        }
        UE_LOGI("pc-power-drill: the client left while the host's chain was in flight");
        return true;
    }
}

bool ActAlone(coop::net::Session& s, const LP::View& v) {
    if (g_phase == 0) {
        // The last client's leave has to have run: it clears the counts the step's base is read from.
        if (!g_leftSeen || s.connectedPeerCount() != 0) return false;
        g_run.base.refused = RefusedNow();
        if (Press(kPowerAction)) g_phase = 1;
        return false;
    }
    if (!Settled(v)) return false;
    g_aloneFirst = v.power.isOpened;
    return Press(kPowerAction);
}

bool Act(coop::net::Session& s, const LP::View& v) {
    switch (g_step) {
    case Step::Rest:
        return !v.power.isOpened || Press(kPowerAction);
    case Step::ClientPower:
        return ClientPressed(s);
    case Step::HostPower:
        return Press(kPowerAction);
    case Step::BothPress:
        // The word goes before the press, so the client presses before the host's level can reach it.
        if (g_phase == 0) {
            SendWord(s, Word::Press, static_cast<uint32_t>(g_step));
            g_phase = 1;
            Press(kPowerAction);
            return false;
        }
        return g_run.pressedStep == static_cast<uint32_t>(g_step) && Answered();
    case Step::RefusedPress:
        if (g_phase == 0) {
            if (Press(kPowerAction)) g_phase = 1;
            return false;
        }
        if (!v.tracker.SecondPending() || v.tracker.FirstPending()) return false;  // the second delay has not begun
        g_run.sawSecondResume = false;
        return Press(kEnterAction) && Press(kPowerAction);
    case Step::DenyHeld: return ActDeny(s);
    case Step::Hit:      return ActHit(v);
    case Step::Blackout: return ActBlackout(v);
    case Step::Zombie:   return ActZombie(v);
    case Step::LeaveMid: return ActLeave(s, v);
    case Step::HostAlone: return ActAlone(s, v);
    default:             return false;
    }
}

// A failure that leaves no rest to wait for: the refused press's chain has written isOpened and the level still
// says one in flight, with no node due.
bool Broken(const LP::View& v) {
    if (g_step != Step::RefusedPress || !g_run.sawSecondResume || v.power.anim || !v.tracker.InFlight()) return false;
    Finish(RV::Outcome::Fail,
           "walk step refused-press: the host's second delay has run and its level still says a chain (chain=%u "
           "target=%u, p15=%d p315=%d) with no node due; armed +%u (expected 1)",
           static_cast<unsigned>(v.level.chain), static_cast<unsigned>(v.level.target), v.tracker.FirstPending(),
           v.tracker.SecondPending(), ArmedSince());
    return true;
}

void Judge(const LP::View& v) {
    const Spec& spec = SpecOf(g_step);
    const Answer& a = g_run.answer;
    const bool host = v.power.isOpened;
    const bool want = spec.expect < 0 ? host : spec.expect != 0;
    const uint32_t armed = ArmedSince();
    const unsigned long long refused = RefusedSince();
    bool pass = host == want && (!spec.askClient || a.opened == want) &&
                (spec.armed < 0 || armed == static_cast<uint32_t>(spec.armed));
    char note[128] = {};
    if (g_step == Step::DenyHeld) {
        pass = pass && refused == 1 && a.sounds == 1;
        std::snprintf(note, sizeof(note), "; refused +%llu (expected 1), refusal sounds %u (expected 1)", refused,
                      a.sounds);
    } else if (g_step == Step::Hit) {
        pass = pass && g_run.sawUnknownTarget;
        std::snprintf(note, sizeof(note), "; an unknown target between: %s", g_run.sawUnknownTarget ? "seen" : "NOT seen");
    } else if (g_step == Step::HostAlone) {
        pass = pass && !g_aloneFirst && refused == 0;
        std::snprintf(note, sizeof(note), "; host %d then %d (expected 0, 1), refused +%llu (expected 0)",
                      g_aloneFirst, host, refused);
    }
    char gap[96], text[320], due[12] = "any";
    if (spec.armed >= 0) std::snprintf(due, sizeof(due), "%d", spec.armed);
    const char* client = !spec.askClient ? "none" : a.opened ? "1" : "0";
    std::snprintf(text, sizeof(text), "walk step %s: host isOpened=%d, client %s, expected %d; armed +%u (expected "
                  "%s)%s%s", spec.name, host, client, want, armed, due, note, GapText(gap));
    if (!pass) {
        // The first step only puts both computers off: its failure measures nothing.
        Finish(g_step == Step::Rest ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s", text);
        return;
    }
    UE_LOGI("pc-power-drill: PASS %s", text);
    if (g_step == Step::DenyHeld) DO::Drop(kClaimKey, DO::LaneDriver(g_lane));
    if (g_step == Step::HostAlone) {
        g_step = Step::Done;
        Finish(RV::Outcome::Pass, "walk: every step held (%s)", text);
        return;
    }
    Go(static_cast<Step>(static_cast<uint8_t>(g_step) + 1));
}

void WalkTick(coop::net::Session& s) {
    const LP::View v = LP::Read();
    if (g_step == Step::WaitClient) {
        if (!g_run.clientReady) {
            // The boot before the client's world is the rig's to watch.
            if (s.IsSlotWorldReady(1)) Bound("the client's ready word");
            return;
        }
        if (!v.computer || !v.watching) {
            Finish(RV::Outcome::Invalid, "the host's computer or the watch on its graph is not there");
            return;
        }
        SendWord(s, Word::Walk, 0);
        EndWait();
        g_step = Step::Walk;
        return;
    }
    if (g_step == Step::Walk) {
        // The walk ends on the client, with its own bound and its own INVALID.
        if (g_run.atComputer) Go(Step::Rest);
        return;
    }
    if (g_step == Step::Done) return;
    const Spec& spec = SpecOf(g_step);
    switch (g_stage) {
    case Stage::Act:
        if (!Act(s, v)) {
            Bound(spec.name);
            return;
        }
        g_stage = Stage::Settle;  // the computer is read again from the next tick
        EndWait();
        return;
    case Stage::Settle:
        if (Broken(v)) return;
        if (!Settled(v)) {
            Bound(spec.name);
            return;
        }
        EndWait();
        if (!spec.askClient) {
            Judge(v);
            return;
        }
        Ask(s, v);
        g_stage = Stage::Report;
        return;
    case Stage::Report:
        if (!g_run.answer.in) {
            Bound(spec.name);
            return;
        }
        EndWait();
        Judge(v);
        return;
    }
}

// The claim the held step takes is dropped by the step; a claim the world ends needs nothing of the drill.
void OnClaimEnd(const wchar_t*, DO::EndCause, uint8_t) {}

}  // namespace

// ---- the shared means ----------------------------------------------------------------------------------------

Run& State() { return g_run; }

void NewStep() {
    g_run.base.armed = LP::Read().counts.armed;
    g_run.base.refused = RefusedNow();
    g_run.base.served = ServedNow();
    g_run.base.asked = PI::CountsNow().asked;
    g_run.hostStarted = g_run.clientStarted = false;
    g_run.sawUnknownTarget = g_run.sawSecondResume = false;
    g_run.answer = {};
    g_run.boundAt = 0;
    g_run.begun = true;
}

uint32_t ArmedSince() { return LP::Read().counts.armed - g_run.base.armed; }
uint64_t RefusedSince() { return RefusedNow() - g_run.base.refused; }

bool Answered() { return ServedNow() - g_run.base.served >= PI::CountsNow().asked - g_run.base.asked; }

void Ask(coop::net::Session& s, const LP::View& v) {
    g_run.answer = {};
    ++g_run.askSeq;
    uint32_t arg = g_run.askSeq & 0xFF;
    if (v.power.isOpened) arg |= kAskOpened;
    if (v.power.powered) arg |= kAskPowered;
    SendWord(s, Word::Ask, arg);
}

bool Flip(bool wantOn) {
    bool on = false;
    void* const player = coop::players::Registry::Get().Local();
    if (!LightOn(on) || on == wantOn || !PC::PressLever(PC::Panel(), player, kLightBit) || !LightOn(on) ||
        on != wantOn) {
        Finish(RV::Outcome::Invalid, wantOn ? "the light breaker did not come back on"
                                            : "the light breaker did not go off");
        return false;
    }
    UE_LOGI("pc-power-drill: host %s the light breaker", wantOn ? "restored" : "threw");
    return true;
}

void Bound(const char* what) {
    const uint64_t now = ::GetTickCount64();
    if (g_run.boundAt == 0) {
        g_run.boundAt = now;
        return;
    }
    if (now - g_run.boundAt <= kBoundMs) return;
    const LP::View v = LP::Read();
    Finish(RV::Outcome::Invalid,
           "%s: no end in %llu s (host p15=%d p315=%d isOpened=%d anim=%d powered=%d; client ready=%d pressed step %u "
           "answered=%d)", what, static_cast<unsigned long long>(kBoundMs / 1000), v.tracker.FirstPending(), v.tracker.SecondPending(),
           v.power.isOpened, v.power.anim, v.power.powered, g_run.clientReady, g_run.pressedStep, g_run.answer.in);
}

void EndWait() { g_run.boundAt = 0; }

const char* GapText(char (&out)[96]) {
    out[0] = '\0';
    if (!g_run.hostStarted || !g_run.clientStarted) return out;
    int32_t gap = static_cast<int32_t>((g_run.clientStart - g_run.hostStart) & 0xFFFFFF);
    if (gap & 0x800000) gap -= 0x1000000;
    std::snprintf(out, sizeof(out), "; the client's chain started %d ms after the host's", gap);
    return out;
}

void Install() {
    if (g_lane == DO::kNoLane) g_lane = DO::RegisterLane("laptop_power_drill", &OnClaimEnd, kClaimKeepMs);
}

void Tick(coop::net::Session& s) {
    switch (ArmNow()) {
    case Arm::Walk:    WalkTick(s); break;
    case Arm::JoinOn:  JoinOnTick(s); break;
    case Arm::JoinMid: JoinMidTick(s); break;
    case Arm::Alone:   AloneTick(s); break;
    case Arm::Off:     break;
    }
}

void OnWord(Word word, uint32_t arg) {
    switch (word) {
    case Word::Ready:
        g_run.clientReady = true;
        g_run.begun = true;
        break;
    case Word::AtComputer: g_run.atComputer = true; break;
    case Word::Pressed:    g_run.pressedStep = arg; break;
    case Word::ChainStart:
        if (!g_run.clientStarted) {
            g_run.clientStarted = true;
            g_run.clientStart = arg;
        }
        break;
    case Word::Report:
        if ((arg & 0xFF) != (g_run.askSeq & 0xFF)) break;
        g_run.answer.in = true;
        g_run.answer.opened = (arg & kReportOpened) != 0;
        g_run.answer.hostKnown = (arg & kReportHostKnown) != 0;
        g_run.answer.firstChain = (arg & kReportFirstChain) != 0;
        g_run.answer.sounds = (arg >> kSoundsShift) & 0xF;
        g_run.answer.presses = (arg >> kPressesShift) & 0xF;
        g_run.answer.shortened = (arg >> kShortenedShift) & 0xF;
        break;
    default: break;
    }
}

void OnFollowed(const LP::Followed& f) {
    if (f.entry == LP::kEntrySecondResume) g_run.sawSecondResume = true;
    if (f.level.target == LP::kTargetUnknown) g_run.sawUnknownTarget = true;
    if (f.entry == LP::kEntryPress && !f.before.anim && f.after.anim && !g_run.hostStarted) {
        g_run.hostStarted = true;
        g_run.hostStart = static_cast<uint32_t>(::GetTickCount64() & 0xFFFFFF);
    }
}

void OnDisconnect() {
    g_leftSeen = true;
    if (g_run.leaveAsked || !g_run.begun) return;
    Finish(RV::Outcome::Invalid, "the client left, which no step had asked of it");
}

}  // namespace coop::dev::laptop_power_drill::detail::host
