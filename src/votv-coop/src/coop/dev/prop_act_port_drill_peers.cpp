// coop/dev/prop_act_port_drill_peers.cpp -- the clients' half of the ported families' drill: the asker is walked to each step's prop
// by the director and presses the game's own verb on its copy, then says the answer it took; the witness (and, for the join arm,
// the joiner) judges its copies against the host's words. See coop/dev/prop_act_port_drill.h.

#include "prop_act_port_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>
#include <memory>
#include <unordered_map>

namespace coop::dev::prop_act_port_drill::detail {

namespace RV  = coop::rig_verdict;
namespace E   = ue_wrap::engine;
namespace KD  = coop::prop_act_kit::dev;
namespace PAR = coop::prop_act_request;
namespace PAS = coop::prop_act_state;
namespace PF  = coop::prop_act_families;
using coop::net::PropActReason;

namespace {

constexpr uint32_t kBound = 0x7F;   // the witness's word that its copies are bound (the tell arm), as a step
float g_hostTension = -1.f;   // ASKER: the tension the host last told (kTensionFlag)
bool g_driveStarted = false;   // ASKER: the step's drive has been called this arm

uint32_t g_eids[kMaxSteps] = {};
uint8_t g_flags0[kMaxSteps] = {};
int32_t g_value0[kMaxSteps] = {};
size_t g_eidCount = 0, g_initCount = 0;
bool g_inInit = false, g_judge = false, g_boundSaid = false;
size_t g_step = 0;
int g_phase = 0;
uint64_t g_at = 0;
bool g_clocked = false;
KD::Seen g_seenBefore;
uint32_t g_refusedBefore = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
struct Wrote {
    bool seen = false;
    uint8_t flags = 0;
    int32_t value = 0;
};
std::unordered_map<uint32_t, Wrote> g_wrote;   // the join arm: the last snapshot write onto each copy, by element id
uint32_t g_expect[kMaxSteps] = {};
size_t g_expected = 0;
int32_t g_pressV0 = 0;   // a step of several presses: the copy's value before them
uint32_t g_sent = 0;     // and the asks they sent
int32_t g_bornTarget[kMaxSteps] = {};   // the witness: the host's count of what each leftCount step left, once said
bool g_bornPending[kMaxSteps] = {};

void Go(int phase) {
    g_phase = phase;
    g_at = Now();
}
bool Late(const char* why) {
    if (Now() - g_at <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

size_t StepCount() {
    size_t n = 0;
    Steps(n);
    return n;
}
void* Copy(size_t i) { return g_eids[i] ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eids[i])) : nullptr; }
bool Named() { return g_eidCount == StepCount() && g_initCount == StepCount(); }

uint32_t RefusedTotal() {
    uint32_t n = 0;
    for (uint8_t r = 1; r < coop::net::kPropActReasons; ++r) n += PAR::dev::RefusedCount(static_cast<PropActReason>(r));
    return n;
}

void OnWrite(void* prop, uint8_t /*kind*/, const uint8_t* bytes, uint8_t len, bool join) {
    if (!join) return;
    Wrote w{true, len >= 2 ? bytes[1] : (len ? bytes[0] : static_cast<uint8_t>(0)), 0};
    if (len >= 6) std::memcpy(&w.value, bytes + 2, sizeof(w.value));
    g_wrote[EidOf(prop)] = w;
}

// ---- the asker's presses ----

bool Walk(void* to) {
    ue_wrap::FVector at{};
    if (!to || !E::TryGetActorLocation(to, at)) return false;
    g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS);
    return g_walk != nullptr;
}
int WalkState() { return g_walk ? g_walk->state.load() : 2; }

void AskerStep(coop::net::Session& s) {
    size_t n = 0;
    const Step* const steps = Steps(n);
    if (!Named()) {
        if (Now() - g_at > kNameBoundMs) Finish(RV::Outcome::Invalid, "the host never named the steps' props");
        return;
    }
    const Kind kind = CurrentKind();
    if (g_step >= n) return;
    const Step& st = steps[g_step];
    void* const copy = st.cls ? Copy(g_step) : nullptr;
    switch (g_phase) {
    case 0: {   // the copy bound and holding the host's state before the press
        if (st.cls && !copy) return void(Late("a step's copy never appeared"));
        uint8_t f = 0;
        int32_t v = 0;
        if (st.state && (!ReadState(copy, f, v) || f != g_flags0[g_step] || (v & 0xFFFF) != (g_value0[g_step] & 0xFFFF)))
            return void(Late("a step's copy never took the host's state before its press"));
        if (kind == Kind::Gate || !st.cls) return Go(2);
        if (!Walk(copy)) return Finish(RV::Outcome::Invalid, "the walk to step %zu did not start", g_step);
        return Go(1);
    }
    case 1:
        if (WalkState() == 2) return Finish(RV::Outcome::Invalid, "the walk to step %zu (%s) did not arrive", g_step, st.what);
        if (WalkState() == 1 && st.outcome && !st.drive) {   // the walk is the press: the host judges what it leaves, and the asker asks nothing more
            Fact("step %zu (%s): the walk is the press, it has arrived", g_step, st.what);
            ++g_step;
            return Go(0);
        }
        if (WalkState() == 1) Go(2);
        return;
    case 2:   // a hand's item, when the step needs one
        if (st.hold && !coop::dev::drill_hand::TakeIntoHandNow(st.hold, st.holdCls))
            return Finish(RV::Outcome::Invalid, "the hand did not take a %ls", st.hold);
        return Go(3);
    case 3: {
        // The hand shows the step's class (the item it was given), not merely something. Before the step's drive starts only: a drive's
        // own press may change the hand (the hook it plants stays in it, but that is the drive's to judge, not a bound on the step).
        if (st.hold && !g_driveStarted) {
            void* const hand = coop::hand_item::LocalHandActor();
            if (!hand || !coop::hand_item::ClassNameIsA(ue_wrap::reflection::ClassNameOf(hand), st.holdCls))
                return void(Late("the hand never showed its item"));
        }
        if (st.ready && !st.ready(copy)) return void(Late("a step's copy never showed what its press stands on"));
        if (st.drive) {   // the step's own press, over many ticks; the host's outcome word ends the arm
            const bool done = st.drive(copy, g_eids[g_step], !g_driveStarted);
            g_driveStarted = true;
            if (done && !Ended()) {
                g_driveStarted = false;
                ++g_step;
                return Go(0);
            }
            return;
        }
        g_seenBefore = KD::Read();
        g_refusedBefore = RefusedTotal();
        if (kind == Kind::Gate) {
            if (!PressStep(st, copy, g_eids[g_step])) return Finish(RV::Outcome::Invalid, "%s could not be run on its copy", st.what);
            uint8_t f = 0;
            int32_t v = 0;
            ReadState(copy, f, v);
            const bool held = f == g_flags0[g_step] && (v & 0xFFFF) == (g_value0[g_step] & 0xFFFF);
            SendWord(s, (held ? kHeld : kMoved) | static_cast<uint32_t>(g_step));
            return Go(9);
        }
        uint8_t f0 = 0;
        if (st.presses > 1 && !ReadState(copy, f0, g_pressV0))
            return Finish(RV::Outcome::Invalid, "step %zu (%s): the copy's count does not read", g_step, st.what);
        for (uint8_t p = 0; p < st.presses; ++p)
            if (!PressStep(st, copy, g_eids[g_step]))
                return Finish(RV::Outcome::Invalid, "step %zu (%s) could not be pressed", g_step, st.what);
        Fact("step %zu (%s) pressed %u time(s)", g_step, st.what, static_cast<unsigned>(st.presses));
        if (st.presses > 1) {
            // The presses ran in one go, so no state of the host's can have reached the copy: a count that moved is the game's own
            // body run on the copy.
            int32_t v = 0;
            if (!ReadState(copy, f0, v)) return Finish(RV::Outcome::Invalid, "step %zu (%s): the copy's count does not read", g_step, st.what);
            if (v != g_pressV0)
                return Finish(RV::Outcome::Fail, "step %zu (%s): a press ran the game's body on the copy, its count moved %d -> %d with no host state",
                              g_step, st.what, g_pressV0, v);
        }
        g_sent = KD::Read().asked - g_seenBefore.asked;
        if (g_sent == 0 && st.askFollows) return Go(5);
        if (g_sent == 0) {
            SendWord(s, kNotAsked | static_cast<uint32_t>(g_step));
            return Go(9);
        }
        return Go(4);
    }
    case 5:   // a press whose ask follows by the game's own flow (a use's replay): the ask is waited for
        g_sent = KD::Read().asked - g_seenBefore.asked;
        if (g_sent == 0) return void(Late("the press's own flow never asked the host"));
        return Go(4);
    case 4: {   // the answer: a HostRun family's reply, or a client use's closed record (committed or refused)
        bool done = false, granted = false;
        if (st.commit) {
            done = PAR::dev::PendingId() == 0;
            granted = RefusedTotal() == g_refusedBefore;
        } else {
            const KD::Seen now = KD::Read();
            const uint32_t need = st.presses > 1 ? g_sent : 1;   // each ask sent has its own answer
            done = now.replies - g_seenBefore.replies >= need;
            granted = now.granted - g_seenBefore.granted >= need;
        }
        if (!done) return void(Late("a step's answer never came"));
        if (st.presses > 1) {
            // Every ask the host granted spent one: the copy holds the host's count after them and no other.
            int32_t v = 0;
            uint8_t f = 0;
            const int32_t spent = static_cast<int32_t>(KD::Read().granted - g_seenBefore.granted);
            if (!ReadState(copy, f, v)) return Finish(RV::Outcome::Invalid, "step %zu (%s): the copy's count does not read", g_step, st.what);
            if (v < g_pressV0 - spent)
                return Finish(RV::Outcome::Fail, "step %zu (%s): the copy holds %d after %d granted ask(s) of %u sent, below the host's %d",
                              g_step, st.what, v, spent, g_sent, g_pressV0 - spent);
            if (v > g_pressV0 - spent) return void(Late("the host's count never reached the copy"));   // its state is behind the answer
        }
        SendWord(s, (granted ? kGranted : kRefused) | static_cast<uint32_t>(g_step));
        Fact("step %zu (%s) answered %s", g_step, st.what, granted ? "granted" : "refused");
        ++g_step;
        return Go(0);
    }
    default: return;
    }
}

// ---- the witness's and the joiner's judgement ----

void WitnessData(uint32_t w) {
    const uint32_t i = StepOf(w);
    void* const copy = i < kMaxSteps ? Copy(i) : nullptr;
    uint8_t f = 0;
    int32_t v = 0;
    if (!copy || !ReadState(copy, f, v)) return Finish(RV::Outcome::Invalid, "the witness's copy of step %u does not read", i);
    Fact("step %u: the host's state flags %u value %d; this copy flags %u value %d", i, static_cast<unsigned>(FlagsOf(w)), ValueOf(w),
         static_cast<unsigned>(f), v & 0xFFFF);
    size_t n = 0;
    const Step* const steps = Steps(n);
    if (((f ^ FlagsOf(w)) & (i < n ? steps[i].judgeFlags : 0xFF)) != 0 || ((i >= n || steps[i].judgeValue) && (v & 0xFFFF) != ValueOf(w)))
        return Finish(RV::Outcome::Fail, "the witness's copy of step %u (flags %u, value %d) did not take the host's state (flags %u, value %d)",
                      i, static_cast<unsigned>(f), v & 0xFFFF, static_cast<unsigned>(FlagsOf(w)), ValueOf(w));
    if (i < n && steps[i].holds && !steps[i].holds(copy))
        return Finish(RV::Outcome::Fail, "the witness's copy of step %u took the host's state but does not hold what the step leaves", i);
}

// The state lane holds nothing for the copy's class: a state that came for it before it was bound has landed at the bind (and is a
// write seen). One not arrived yet is held by no one; the caller waits out the snapshot for that.
bool StateLaneEmptyFor(void* copy) {
    const PF::Family* const fam = PF::StateFamilyOf(copy);
    return fam && PAS::HeldOf(fam->stateKind) == 0;
}

// Each step is judged when its own event is in: a snapshot write seen on its copy (a state), the copy showing what the step looks
// for, or, with the copy bound and nothing held for it, the snapshot's absence. A step not yet decided waits; the bound says
// INVALID.
void JoinerJudge() {
    size_t n = 0;
    const Step* const steps = Steps(n);
    if (g_expected < n) return void(Late("the joiner never had the host's words"));
    bool waiting = false;
    for (size_t i = 0; i < n; ++i) {
        void* const copy = Copy(i);
        if (steps[i].joinHas) {
            if (copy && steps[i].joinHas(copy, g_expect[i])) continue;
            // The sweep that follows the snapshot's end has run: every spawn the snapshot carried is applied.
            if (copy && coop::join_membership_sweep::HasLoadTailQuiesced())
                return Finish(RV::Outcome::Fail, "the joiner's copy of step %zu (%s) shows nothing of the host's once its snapshot is applied", i,
                              steps[i].what);
            waiting = true;
            continue;
        }
        const auto it = g_wrote.find(g_eids[i]);
        if (it == g_wrote.end() || !it->second.seen) {
            // Nothing held is no proof the state is not on its way: the snapshot is applied once the sweep after it has run.
            if (copy && StateLaneEmptyFor(copy) && coop::join_membership_sweep::HasLoadTailQuiesced())
                return Finish(RV::Outcome::Fail, "the joiner's copy of step %zu took no snapshot of the host's state", i);
            waiting = true;
            continue;
        }
        const bool flagsDiffer = ((it->second.flags ^ FlagsOf(g_expect[i])) & steps[i].judgeFlags) != 0;
        if (flagsDiffer || (steps[i].judgeValue && (it->second.value & 0xFFFF) != ValueOf(g_expect[i])))
            return Finish(RV::Outcome::Fail, "the joiner's step %zu snapshot (flags %u, value %d) is not the host's (flags %u, value %d)", i,
                          static_cast<unsigned>(it->second.flags), it->second.value & 0xFFFF, static_cast<unsigned>(FlagsOf(g_expect[i])),
                          ValueOf(g_expect[i]));
    }
    if (waiting) return void(Late("a joiner's copy was never bound, or its snapshot never settled"));
    Finish(RV::Outcome::Pass, "the joiner's copies took the host's exact state of every step in the snapshot");
}

// The host names each step's prop by two data words, the low half of its element id and then the high (EidWord).
void TakeEidWord(uint32_t w) {
    if (!IsData(w)) return;
    if (FlagsOf(w) == 0) g_eids[g_eidCount] = static_cast<uint32_t>(ValueOf(w));
    else if (FlagsOf(w) == 1) g_eids[g_eidCount++] |= static_cast<uint32_t>(ValueOf(w)) << 16;
}

void OnWord(coop::net::Session& s, Who who, uint32_t w) {
    const size_t n = StepCount();
    if (CurrentKind() == Kind::Join) {
        if (!g_judge) {
            if (w == kJudge) g_judge = true;
            else if (g_eidCount < n) TakeEidWord(w);
        } else if (IsData(w) && g_expected < n) {
            g_expect[g_expected++] = w;
            g_at = Now();   // the joiner's wait counts from the host's words
        }
        return;
    }
    if (g_eidCount < n) {
        TakeEidWord(w);
        return;
    }
    if (w == kInit) {
        g_inInit = true;
        return;
    }
    if (g_inInit && IsData(w) && g_initCount < n) {
        g_flags0[g_initCount] = FlagsOf(w);
        g_value0[g_initCount++] = ValueOf(w);
        if (g_initCount == n) {
            g_inInit = false;
            Go(0);   // the steps are named: each wait counts from here
            Fact("the host named %zu steps: eids %u %u %u %u", n, g_eids[0], n > 1 ? g_eids[1] : 0u, n > 2 ? g_eids[2] : 0u,
                 n > 3 ? g_eids[3] : 0u);
        }
        return;
    }
    if (IsData(w) && FlagsOf(w) == kTensionFlag) {   // what the host derives for the step's hook: the asker's lines carry it
        if (who == Who::Asker) g_hostTension = static_cast<float>(ValueOf(w));
        return;
    }
    if (IsData(w) && FlagsOf(w) == kOutcomeFlag) {
        // The host's copy holds the step's outcome, its state told ahead of this word: this client's copy must hold it now, and its
        // own run of the game's body must never have happened.
        size_t steps = 0;
        const Step* const all = Steps(steps);
        const uint32_t i = StepOf(w);
        void* const copy = i < kMaxSteps ? Copy(i) : nullptr;
        if (i >= steps || !all[i].outcome) return;
        const char* const me = who == Who::Asker ? "asker's" : "witness's";
        if (!copy) return Finish(RV::Outcome::Invalid, "the %s copy of step %u does not exist", me, i);
        if (!all[i].outcome(copy))
            return Finish(RV::Outcome::Fail, "step %u (%s): the host's copy holds its outcome and the %s copy does not show it", i,
                          all[i].what, me);
        Fact("step %u (%s): the %s copy shows what the host's holds", i, all[i].what, me);
        SendWord(s, (who == Who::Asker ? kGranted : kTook) | i);
        return;
    }
    if (IsData(w) && who == Who::Witness && FlagsOf(w) == kBornFlag) {
        // What a step left on the host, counted: the witness's count must come to it.
        size_t steps = 0;
        const Step* const all = Steps(steps);
        const uint32_t i = StepOf(w);
        if (i < steps && all[i].leftCount) {
            g_bornTarget[i] = ValueOf(w);
            g_bornPending[i] = true;
            g_at = Now();
        }
        return;
    }
    if (IsData(w) && who == Who::Witness) {
        WitnessData(w);
        if (!Ended()) SendWord(s, kTook | StepOf(w));
    }
}

}  // namespace

float HostTensionSeen() { return g_hostTension; }

void PeerTick(coop::net::Session& s, Who who) {
    if (!g_clocked) {   // a bound counts from the session's start, never from zero
        g_clocked = true;
        Go(0);
    }
    if (CurrentKind() == Kind::Join) PAS::dev::SetOnWrite(&OnWrite);
    uint32_t w = 0;
    while (NextWord(w)) {
        if (Ended()) return;
        OnWord(s, who, w);
    }
    if (Ended()) return;
    {
        // The game's own body run on a client's copy is known the moment it runs: FAIL at once, ahead of any word.
        size_t n = 0;
        const Step* const steps = Steps(n);
        for (size_t i = 0; i < n; ++i)
            if (steps[i].localRuns && steps[i].localRuns() != 0)
                return Finish(RV::Outcome::Fail, "step %zu (%s): the game's own body ran on this client's copy, which the host alone runs", i,
                              steps[i].what);
    }
    const Kind kind = CurrentKind();
    if (kind == Kind::Join) {
        if (who == Who::Witness && g_judge) JoinerJudge();
        return;
    }
    if (who == Who::Asker) {
        if (kind != Kind::Tell) AskerStep(s);
        return;
    }
    // The witness: in the tell arm, its copies bound is the host's cue to press.
    if (kind == Kind::Tell && Named() && !g_boundSaid && Copy(0)) {
        g_boundSaid = true;
        SendWord(s, kTook | kBound);
    }
    // What a step left on the host reaches this copy of the world: its count comes to the host's, and the host is told.
    size_t n = 0;
    const Step* const steps = Steps(n);
    for (size_t i = 0; i < n && i < kMaxSteps; ++i) {
        if (!g_bornPending[i]) continue;
        if (steps[i].leftCount() >= g_bornTarget[i]) {
            g_bornPending[i] = false;
            Fact("step %zu: this copy of the world holds what the host's step left (%d)", i, steps[i].leftCount());
            SendWord(s, kTook | static_cast<uint32_t>(i));
        } else if (Late("what the host's step left never reached the witness's copy of the world")) {
            return;
        }
    }
}

void PeerArmReset() {
    PeerReset();
    for (size_t i = 0; i < kMaxSteps; ++i) {
        g_eids[i] = 0;
        g_flags0[i] = 0;
        g_value0[i] = 0;
        g_expect[i] = 0;
    }
}

void PeerReset() {
    g_clocked = false;
    g_hostTension = -1.f;
    g_driveStarted = false;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_eidCount = g_initCount = g_expected = 0;
    g_inInit = g_judge = g_boundSaid = false;
    g_step = 0;
    g_phase = 0;
    g_wrote.clear();
    for (size_t i = 0; i < kMaxSteps; ++i) g_bornPending[i] = false;
}

}  // namespace coop::dev::prop_act_port_drill::detail
