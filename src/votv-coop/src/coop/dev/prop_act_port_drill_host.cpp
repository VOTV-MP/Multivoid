// coop/dev/prop_act_port_drill_host.cpp -- the host's half of the ported families' drill: the props it spawns and seeds, the words it
// sends, and the verdicts it decides at its own events (a verb it ran for the asker, a commit it took, a word behind an answer). See
// coop/dev/prop_act_port_drill.h.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/element/player.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_host.h"

#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

namespace coop::dev::prop_act_port_drill::detail {

namespace RV  = coop::rig_verdict;
namespace PAH = coop::prop_act_host;
namespace CR  = ue_wrap::class_resolve;
namespace E   = ue_wrap::engine;
using coop::net::PropActReason;

namespace {

constexpr float kAheadCm = 160.f, kApartCm = 130.f;
constexpr uint32_t kBound = 0x7F;   // the witness's word that its copies are bound (the tell arm), as a step

enum class St : uint8_t { WaitPeers, Spawn, WaitEids, Run };
St g_st = St::WaitPeers;
uint64_t g_at = 0;
coop::net::Session* g_s = nullptr;
ue_wrap::CachedObjRef g_props[kMaxSteps];
void* g_raw[kMaxSteps] = {};          // the props as spawned, compared by address only (a step's verb may end its prop)
uint8_t g_flags0[kMaxSteps] = {};     // each state step's state before the asker's press
int32_t g_value0[kMaxSteps] = {};
bool g_ran[kMaxSteps] = {}, g_took[kMaxSteps] = {}, g_answered[kMaxSteps] = {};
uint32_t g_commitBase = 0, g_committed = 0, g_wrongBase = 0, g_refusedBase = 0;
uint32_t g_refusedTaken = 0;   // the refusals the arm's steps expected and the family's judge made
int32_t g_leftBase[kMaxSteps] = {};   // each leftCount step's count before the press
bool g_leftWait[kMaxSteps] = {};      // a leftCount step ran and its count has not risen yet
uint64_t g_leftAt[kMaxSteps] = {};    // when it ran
bool g_watchFresh[kMaxSteps] = {true, true, true, true, true, true};   // a hostWatch step's observer has not run yet this arm

// A family's refusals of a fit or an apply, summed: a commit counts as taken before its family's apply runs, so a step whose apply
// made nothing is told by these rising.
uint32_t FamilyRefusals() {
    using T = PAH::Tally;
    return PAH::TallyOf(T::FitFamilyArg) + PAH::TallyOf(T::FitFamilyRule) + PAH::TallyOf(T::FitFamilyHand) +
           PAH::TallyOf(T::FitFamilyUnread);
}
bool g_witnessReady = false, g_judgeSent = false, g_pressed = false;

void Go(St s) {
    g_st = s;
    g_at = Now();
}

bool Late(const char* why) {
    if (Now() - g_at <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

bool NeedsWitness() { return CurrentKind() != Kind::Join; }

void* Spawn(const wchar_t* cls, size_t i, float aheadUU) {
    void* const me = coop::players::Registry::Get().Local();
    const CR::Resolved r = CR::ResolveClass(cls, CR::AnyFamily(), CR::Load::Immediate);
    ue_wrap::FVector at{};
    if (r.state != CR::ClassState::Found || !r.cls || !me || !E::TryGetActorLocation(me, at)) return nullptr;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    const float aside = (static_cast<float>(i) - 1.f) * kApartCm;
    const float ahead = aheadUU > 0.f ? aheadUU : kAheadCm;
    const ue_wrap::FVector to{at.X + fwd.X * ahead - fwd.Y * aside, at.Y + fwd.Y * ahead + fwd.X * aside, at.Z + 30.f};
    void* const a = E::BeginDeferredSpawn(r.cls, to, ue_wrap::FRotator{});
    if (!a) return nullptr;
    ue_wrap::spawner_stamp::Stamp(r.cls, a);
    return E::FinishDeferredSpawn(a, to, ue_wrap::FRotator{}) ? a : nullptr;
}

// A step's element id to every peer (slot below zero) or to one, as the two data words no control word can be read out of.
void SendEid(coop::net::Session& s, int slot, size_t step, uint32_t eid) {
    for (const bool high : {false, true}) {
        const uint32_t w = EidWord(static_cast<uint32_t>(step), eid, high);
        if (slot < 0) SendWord(s, w);
        else SendWordTo(s, slot, w);
    }
}

void StateWord(size_t i, void* prop) {
    uint8_t f = 0;
    int32_t v = 0;
    if (!ReadState(prop, f, v)) return Finish(RV::Outcome::Invalid, "step %zu's prop does not read its state on the host", i);
    SendWord(*g_s, Data(static_cast<uint32_t>(i), f, v));
}

// A step ran on the host (its verb, or its commit): its state moved, and the witness is sent it.
void StepRan(size_t i, void* prop) {
    size_t n = 0;
    const Step& st = Steps(n)[i];
    g_ran[i] = true;
    if (st.holds && !st.holds(prop))
        return Finish(RV::Outcome::Fail, "step %zu (%s) ran on the host and its prop does not hold what the step should leave", i, st.what);
    if (st.leftCount) {
        // A birth may land at the next task, not as the apply returns: the count is judged by RunPolls when it rises.
        g_leftWait[i] = true;
        g_leftAt[i] = Now();
        Fact("step %zu (%s) ran on the host: its leftover is awaited (count %d)", i, st.what, g_leftBase[i]);
        return;
    }
    if (!st.state) {
        Fact("step %zu (%s) ran on the host", i, st.what);
        return;
    }
    uint8_t f = 0;
    int32_t v = 0;
    if (!ReadState(prop, f, v)) return Finish(RV::Outcome::Invalid, "step %zu's prop does not read its state on the host", i);
    if (f == g_flags0[i] && v == g_value0[i])
        return Finish(RV::Outcome::Fail, "step %zu (%s) ran on the host and its state did not move (flags %u value %d)", i, st.what,
                      static_cast<unsigned>(f), v);
    Fact("step %zu (%s) ran on the host: flags %u -> %u, value %d -> %d", i, st.what, static_cast<unsigned>(g_flags0[i]),
         static_cast<unsigned>(f), g_value0[i], v);
    SendWord(*g_s, Data(static_cast<uint32_t>(i), f, v));
}

// The host's own event of a verb it ran for a client (prop_act's HostRun).
void OnRan(uint8_t slot, const coop::net::PropActRequestPayload& req, void* target) {
    if (Ended() || slot != kAskerSlot) return;
    if (CurrentKind() == Kind::Forged)
        return Finish(RV::Outcome::Fail, "the forged ask, naming another player, ran on the host");
    size_t n = 0;
    const Step* const steps = Steps(n);
    for (size_t i = 0; i < n; ++i) {
        if (g_ran[i] || steps[i].commit || steps[i].outcome || steps[i].family != req.family) continue;
        // A step on no prop of the drill's, or whose ask names the asker's player, is the first of its family not run.
        if (steps[i].cls && !steps[i].ownPlayer && target != g_raw[i]) continue;
        if (steps[i].refused)
            return Finish(RV::Outcome::Fail, "step %zu (%s): the host ran an ask whose proof is wrong", i, steps[i].what);
        return StepRan(i, target);
    }
}

// Each step's prop given what its press stands on, then each state step's state before the press read.
void Seed() {
    size_t n = 0;
    const Step* const steps = Steps(n);
    for (size_t i = 0; i < n; ++i) {
        // A step on no prop of the drill's is seeded too (null): it sets up what its press stands on in the world itself.
        if (void* const p = g_props[i].Get(); steps[i].seed && (p || !steps[i].cls)) steps[i].seed(p);
        if (Ended()) return;
    }
    for (size_t i = 0; i < n; ++i) {
        if (steps[i].state && g_props[i].Get()) ReadState(g_props[i].Get(), g_flags0[i], g_value0[i]);
        g_leftBase[i] = steps[i].leftCount ? steps[i].leftCount() : 0;
    }
}

void Setup(coop::net::Session& s) {
    for (bool& f : g_watchFresh) f = true;
    Seed();
    if (Ended()) return;
    PAH::dev::SetOnHostRun(&OnRan);
    g_commitBase = PAH::CommitsOf(kAskerSlot, PAH::internal::CommitStep::FamilyApply);
    g_refusedBase = FamilyRefusals();
    g_wrongBase = PAH::AnsweredFor(kAskerSlot, PropActReason::WrongFamily);
    size_t n = 0;
    Steps(n);
    if (CurrentKind() != Kind::Join) {
        // The forged arm's one step names the witness's player as the host knows it, which the asker's ask then names.
        const coop::element::Player* const other = coop::players::Registry::Get().GetPlayerElement(kWitnessSlot);
        for (size_t i = 0; i < n; ++i)
            SendEid(s, -1, i, CurrentKind() == Kind::Forged ? (other ? static_cast<uint32_t>(other->GetId()) : 0u)
                                                            : g_props[i].Get() ? EidOf(g_props[i].Get()) : 0u);
        SendWord(s, kInit);
        for (size_t i = 0; i < n; ++i) SendWord(s, Data(static_cast<uint32_t>(i), g_flags0[i], g_value0[i]));
    }
    Fact("%zu steps set up and named: eids %u %u %u %u", n, EidOf(g_props[0].Get()), n > 1 ? EidOf(g_props[1].Get()) : 0u,
         n > 2 ? EidOf(g_props[2].Get()) : 0u, n > 3 ? EidOf(g_props[3].Get()) : 0u);
    Go(St::Run);
}

// The join arm: when the witness's world is ready (it joined after the seeds), its snapshot is behind; the host's state is named.
void JoinLife(coop::net::Session& s) {
    if (g_st != St::Run || g_judgeSent || !s.IsSlotWorldReady(kWitnessSlot)) return;
    size_t n = 0;
    Steps(n);
    for (size_t i = 0; i < n; ++i) SendEid(s, kWitnessSlot, i, EidOf(g_props[i].Get()));
    SendWordTo(s, kWitnessSlot, kJudge);
    const Step* const steps = Steps(n);
    for (size_t i = 0; i < n; ++i) {
        uint8_t f = 0;
        int32_t v = 0;
        ReadState(g_props[i].Get(), f, v);
        if (steps[i].joinValue) v = steps[i].joinValue(g_props[i].Get());   // read now, as the word is sent
        SendWordTo(s, kWitnessSlot, Data(static_cast<uint32_t>(i), f, v));
    }
    g_judgeSent = true;
    Fact("the joiner's world is ready: its snapshot is behind, the host's state of %zu props is named", n);
}

void OnWord(uint32_t w) {
    size_t n = 0;
    const Step* const steps = Steps(n);
    const uint32_t i = StepOf(w);
    if (IsData(w)) return;
    const uint32_t c = ControlOf(w);
    if (c == kTook && i == kBound && CurrentKind() == Kind::Tell && !g_pressed) {
        // The witness's copy is bound: the host's own player presses the step, and its family's watch tells the witness.
        void* const prop = g_props[0].Get();
        if (!prop || !PressStep(steps[0], prop, EidOf(prop)))
            return Finish(RV::Outcome::Invalid, "the host's own press of %s could not run", steps[0].what);
        g_pressed = true;
        StepRan(0, prop);
        return;
    }
    if (i >= n) return;
    switch (c) {
    case kNotAsked: return Finish(RV::Outcome::Fail, "step %u (%s): the asker's press sent no ask, its copy ran it alone", i, steps[i].what);
    case kRefused:
        if (CurrentKind() == Kind::Forged) {
            if (PAH::AnsweredFor(kAskerSlot, PropActReason::WrongFamily) <= g_wrongBase)
                return Finish(RV::Outcome::Invalid, "the forged ask was refused, but not by the family's judge");
            return Finish(RV::Outcome::Pass, "an ask naming another player was refused by its family's judge and ran nothing");
        }
        if (steps[i].refused) {
            // Refused by its family's judge (a family refusal rose), and the prop left as it stood.
            if (FamilyRefusals() < g_refusedBase + g_refusedTaken + 1)
                return Finish(RV::Outcome::Invalid, "step %u (%s) was refused, but not by its family's judge", i, steps[i].what);
            ++g_refusedTaken;
            if (steps[i].holds && !steps[i].holds(g_props[i].Get()))
                return Finish(RV::Outcome::Fail, "step %u (%s): the refused ask moved the host's prop", i, steps[i].what);
            g_ran[i] = g_answered[i] = true;
            Fact("step %u (%s) refused by its family's judge, the host's prop unmoved", i, steps[i].what);
            break;
        }
        return Finish(RV::Outcome::Fail, "step %u (%s): the host refused the asker's ask", i, steps[i].what);
    case kGranted:
        if (CurrentKind() == Kind::Forged) return Finish(RV::Outcome::Fail, "the forged ask was granted");
        if (steps[i].refused) return Finish(RV::Outcome::Fail, "step %u (%s): an ask whose proof is wrong was granted", i, steps[i].what);
        if (!g_ran[i]) return Finish(RV::Outcome::Fail, "step %u (%s): the ask was granted and the host never ran it", i, steps[i].what);
        g_answered[i] = true;
        break;
    case kTook: g_took[i] = true; break;
    case kHeld: {
        uint8_t f = 0;
        int32_t v = 0;
        ReadState(g_props[0].Get(), f, v);
        if (f != g_flags0[0] || v != g_value0[0]) return Finish(RV::Outcome::Invalid, "the host's %s moved before the asker's word", steps[0].what);
        return Finish(RV::Outcome::Pass, "the asker's copy did not move under %s: the body is the host's alone", steps[0].what);
    }
    case kMoved:
        return Finish(RV::Outcome::Fail, "the asker's copy moved on its own under %s: the host-only body ran there", steps[0].what);
    default: break;
    }
}

void RunPolls() {
    size_t n = 0;
    const Step* const steps = Steps(n);
    // A leftCount step that ran: its count has risen over the one before the press, or the bound says INVALID (never a FAIL: a
    // birth's landing is not an event this poll can pin to the apply).
    for (size_t i = 0; i < n; ++i) {
        if (!g_leftWait[i]) continue;
        const int32_t now = steps[i].leftCount();
        if (now > g_leftBase[i]) {
            g_leftWait[i] = false;
            Fact("step %zu (%s): it left %d -> %d", i, steps[i].what, g_leftBase[i], now);
            SendWord(*g_s, Data(static_cast<uint32_t>(i), kBornFlag, now));
        } else if (Now() - g_leftAt[i] > kBoundMs) {
            return Finish(RV::Outcome::Invalid, "step %zu (%s) ran on the host and its leftover never counted", i, steps[i].what);
        }
    }
    // A step's observer (a log, a word of what the host reads), called every tick of the run with the step's prop.
    for (size_t i = 0; i < n; ++i) {
        void* const prop = steps[i].hostWatch ? g_props[i].Get() : nullptr;
        if (!prop) continue;
        steps[i].hostWatch(*g_s, prop, static_cast<uint32_t>(i), g_watchFresh[i]);
        g_watchFresh[i] = false;
        if (Ended()) return;
    }
    // An outcome step: its prop's own outcome, whoever's ask or overlap caused it. The witness is sent the word once it holds, after the
    // state the host's change told, and says whether its copy shows it; the walk's own bound (plus the wake's) says INVALID.
    for (size_t i = 0; i < n; ++i) {
        if (!steps[i].outcome || g_ran[i]) continue;
        void* const prop = g_props[i].Get();
        if (prop && steps[i].outcome(prop)) {
            g_ran[i] = true;   // answered by the asker's word, once its own copy shows it too
            Fact("step %zu (%s): the host's copy holds its outcome", i, steps[i].what);
            SendWord(*g_s, Data(static_cast<uint32_t>(i), kOutcomeFlag, 0));
        } else if (Now() - g_at > kBoundMs + static_cast<uint64_t>(kWalkDeadlineS) * 1000) {
            return Finish(RV::Outcome::Invalid, "step %zu (%s): the host's copy never held its outcome", i, steps[i].what);
        }
    }
    // A commit taken: the step it answers is the first client-use step not run yet (the asker asks one at a time).
    const uint32_t commits = PAH::CommitsOf(kAskerSlot, PAH::internal::CommitStep::FamilyApply) - g_commitBase;
    while (g_committed < commits) {
        ++g_committed;
        for (size_t i = 0; i < n; ++i)
            if (steps[i].commit && !g_ran[i]) {
                if (FamilyRefusals() != g_refusedBase + g_refusedTaken)
                    return Finish(RV::Outcome::Fail, "step %zu (%s): its commit came and its family refused the apply", i,
                                  steps[i].what);
                StepRan(i, g_props[i].Get());
                break;
            }
        if (Ended()) return;
    }
    const Kind kind = CurrentKind();
    if (kind == Kind::Gate || kind == Kind::Forged || kind == Kind::Join) return;
    for (size_t i = 0; i < n; ++i)
        if (!g_ran[i] || (kind != Kind::Tell && !g_answered[i]) || ((steps[i].state || steps[i].leftCount || steps[i].outcome) && !g_took[i])) return;
    Finish(RV::Outcome::Pass, "every step ran on the host%s",
           kind == Kind::Tell ? " and the witness's copy took it" : ", the witness's copies took each state");
}

}  // namespace

void HostTick(coop::net::Session& s) {
    g_s = &s;
    if (CurrentKind() == Kind::Join) JoinLife(s);
    // A commit is taken at its arrival, ahead of the asker's word behind it on the one stream: it is read before the words.
    if (g_st == St::Run) RunPolls();
    if (Ended()) return;
    uint32_t w = 0;
    while (NextWord(w)) {
        if (Ended()) return;
        OnWord(w);
    }
    if (Ended()) return;
    switch (g_st) {
    case St::WaitPeers:
        if (!s.IsSlotWorldReady(kAskerSlot) || (NeedsWitness() && !s.IsSlotWorldReady(kWitnessSlot))) return;
        Go(St::Spawn);
        return;
    case St::Spawn: {
        size_t n = 0;
        const Step* const steps = Steps(n);
        for (size_t i = 0; i < n; ++i) {
            if (!steps[i].cls) continue;
            g_raw[i] = Spawn(steps[i].cls, i, steps[i].aheadUU);
            g_props[i].Set(g_raw[i]);
            if (!g_raw[i]) return Finish(RV::Outcome::Invalid, "the host could not spawn a %ls", steps[i].cls);
        }
        Go(St::WaitEids);
        return;
    }
    case St::WaitEids: {
        size_t n = 0;
        const Step* const steps = Steps(n);
        for (size_t i = 0; i < n; ++i)
            if (steps[i].cls && !EidOf(g_props[i].Get())) return void(Late("the spawned props never took element ids"));
        // The forged ask names the witness's player, which the judge resolves to its puppet's body: it is named once that body
        // stands (a witness just joined may have no puppet yet, and the ask would be refused as gone, not by the family's judge).
        if (CurrentKind() == Kind::Forged) {
            coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kWitnessSlot);
            if (!rp || !rp->valid()) return void(Late("the witness's puppet never stood on the host"));
        }
        Setup(s);
        return;
    }
    case St::Run:
        RunPolls();
        return;
    }
}

// A batch's next arm lays its props on the same known-good spots: what the arm before left there is taken away first (its destroy
// reaches every peer), so nothing it left spoils the next.
void HostArmReset() {
    g_st = St::WaitPeers;
    for (size_t i = 0; i < kMaxSteps; ++i) {
        if (void* const p = g_props[i].Get()) E::DestroyActor(p);
        g_props[i].Reset();
        g_raw[i] = nullptr;
        g_flags0[i] = 0;
        g_value0[i] = 0;
        g_leftBase[i] = 0;
        g_leftWait[i] = false;
        g_ran[i] = g_took[i] = g_answered[i] = false;
        g_watchFresh[i] = true;
    }
    g_commitBase = g_committed = g_wrongBase = g_refusedBase = g_refusedTaken = 0;
    g_witnessReady = g_judgeSent = g_pressed = false;
}

// A session's end: a host with no first client starts the waits over; the props stay for a joiner.
void HostReset() {
    if (g_st != St::Run) g_st = St::WaitPeers;
    g_witnessReady = false;
}

}  // namespace coop::dev::prop_act_port_drill::detail
