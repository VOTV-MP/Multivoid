// coop/dev/self_end_drill_guest.cpp -- see coop/dev/self_end_drill.h: a client's part of `run`, `reds` and
// `join_armed`. The guest sets the leg's red, acts at the host's word and says what it saw, each once: its copy's
// ending cancelled, the word told (or skipped), its own body run, its walk off the mine done, its copy gone; asked, it
// says whether its copy stands; a throw of its that lies still having met nothing is said as not done. The third player
// of `join_armed` only says whether it has the mine, the blasts it applied and whether its copy went.

#include "self_end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/self_end.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

namespace coop::dev::self_end_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace ES = coop::explosion_sync;
namespace N  = coop::net;
namespace SE = coop::self_end;

constexpr uint64_t kGuestBoundMs = 120000;
constexpr int      kCloseTicks = 3;  // the posted blasts applied before the answer
constexpr uint32_t kGone = 0x100u;
constexpr uint64_t kRestMs = 3000;  // a thrown thing this long within kRestCm lies still
constexpr float    kRestCm = 5.f;

enum class Step : uint8_t { Idle, FindMine, Act };

Step     g_step = Step::Idle;
Leg      g_leg = Leg::Flare;
Act      g_act = Act::ThrowFlare;
bool     g_open = false, g_saidWorld = false, g_over = false, g_baselined = false;
bool     g_cancelled = false, g_told = false, g_skipped = false, g_bodyRan = false, g_ended = false, g_have = false;
bool     g_guarded = false;  // the third player: its watch holds and its guard is on
int      g_asked = 0;        // ticks since the host asked about the copy
uint32_t g_eid = 0, g_appliedBase = 0;
int      g_closing = 0;
uint64_t g_since = 0;
Counts   g_base;
bool     g_thrown = false;  // the leg's throw is out
Vec      g_restAt{};
uint64_t g_restSince = 0;

uint32_t Applied() {
    const ES::Counters c = ES::GetCounters();
    return c.applied[0] + c.applied[1] + c.applied[2];
}

void Go(Step step) {
    g_step = step;
    g_since = ::GetTickCount64();
}

bool Late() { return ::GetTickCount64() - g_since > kGuestBoundMs; }

void SayActed() { Send(Word::kActed); }

void NotDone(Why why) {
    Send(Word::kInvalid, static_cast<uint32_t>(why));
    CancelAct();
    Go(Step::Idle);
}

void* Mirror(uint32_t eid) {
    EL::Element* const el = EL::Registry::Get().Get(static_cast<EL::ElementId>(eid));
    void* const actor = el && el->IsMirror() ? el->GetActor() : nullptr;
    return actor && R::IsLive(actor) ? actor : nullptr;
}

void EndLeg() {
    if (!g_open) return;
    g_open = g_thrown = false;
    g_asked = 0;
    g_restSince = 0;
    CancelAct();
    ImpostorGuestReset();
    SE::dev::SetRed(Red::None);
    EmptyHand(KindOf(g_leg));
    HealthRestore();
    CloseView();
    Go(Step::Idle);
}

void BeginLeg(Leg leg, Red red) {
    EndLeg();
    g_leg = leg;
    g_open = true;
    g_cancelled = g_told = g_skipped = g_bodyRan = g_ended = false;
    SE::dev::SetRed(red);
    GuardHold();
    HealthSave();
    BeginView(KindOf(leg));
    g_base = SE::CountsNow();
    g_appliedBase = Applied();
    if (leg == Leg::Near || leg == Leg::Far) ImpostorGuestBegin(leg);
    Send(Word::kReady);
}

// A contact the guest has no right to: the host's own lithium, never held or thrown here.
void Forge(uint32_t eid) {
    Vec at{};
    N::PropSelfEndPayload p{};
    p.eid = eid;
    p.word = static_cast<uint8_t>(N::PropSelfEndWord::Contact);
    if (void* const me = Me(); me && E::TryGetActorLocation(me, at))
        p.place[0] = at.X, p.place[1] = at.Y, p.place[2] = at.Z;
    if (!Sess()->SendReliable(N::ReliableKind::PropSelfEnd, &p, sizeof(p))) return NotDone(Why::NoSend);
    Send(Word::kForged);
}

void OnAct(uint32_t eid) {
    g_eid = eid;
    switch (g_leg) {
    case Leg::Near:
    case Leg::Far:    return ImpostorGuestCopy(eid);
    case Leg::Forged: return Forge(eid);
    case Leg::Mine:   g_act = Act::WalkMine; return Go(Step::FindMine);
    case Leg::Armed:  g_act = Act::StandMine; return Go(Step::FindMine);
    default:
        g_act = g_leg == Leg::Wall ? Act::ThrowFloor
                : g_leg == Leg::Lithium ? Act::ThrowLithium
                : g_leg == Leg::Comet ? Act::ThrowComet
                                      : Act::ThrowFlare;
        StartAct(g_act, nullptr, &SayActed);
        return Go(Step::Act);
    }
}

void StepOff() {
    g_act = Act::StepOff;
    StartAct(g_act, Mirror(g_eid), &SayActed);
    Go(Step::Act);
}

void ReadWords() {
    Word w;
    int slot = 0;
    uint32_t v = 0;
    while (NextWord(w, slot, v)) {
        if (slot != 0) continue;
        switch (w) {
        case Word::kLeg:      BeginLeg(static_cast<Leg>(v & 0xFFu), static_cast<Red>((v >> 8) & 0xFFu)); break;
        case Word::kAct:      OnAct(v); break;
        case Word::kLookAway: ImpostorGuestLookAway(); break;
        case Word::kStepOff:  StepOff(); break;
        case Word::kAskCopy:  g_asked = 1; break;
        case Word::kLegOver:  EndLeg(); break;
        case Word::kClose:
            if (ModeNow() == Mode::JoinArmed) g_closing = 1;
            else Send(Word::kEcho);
            break;
        case Word::kDone:
            EndLeg();
            GuardPut();
            g_over = true;
            break;
        default: break;
        }
    }
}

void Advance() {
    switch (g_step) {
    case Step::Idle:
        return;
    case Step::FindMine: {
        void* const mine = Mirror(g_eid);
        if (!mine) {
            if (Late()) NotDone(Why::NoThing);
            return;
        }
        ReadView();
        StartAct(g_act, mine, &SayActed);
        return Go(Step::Act);
    }
    case Step::Act: {
        Why why{};
        const ActState r = TickAct(why);
        if (r == ActState::Failed) return NotDone(why);
        if (r == ActState::Working) {
            if (Late()) NotDone(ActWaitsFor());
            return;
        }
        if (g_act == Act::StandMine) Send(Word::kOnMine);
        if (g_act == Act::WalkMine || g_act == Act::StepOff) Send(Word::kWalkedOff);
        if (g_act < Act::WalkMine) g_thrown = true;  // the throws come first in the list
        return Go(Step::Idle);
    }
    }
}

// Each thing the guest saw of its copy, said once, the cancel ahead of the tell.
void Report() {
    const Counts now = SE::CountsNow();
    if (!g_cancelled && now.cancelled > g_base.cancelled) g_cancelled = true, Send(Word::kCancelled);
    if (!g_told && now.told > g_base.told) g_told = true, Send(Word::kTold, now.toldLate > g_base.toldLate ? 1u : 0u);
    if (!g_skipped && now.tellSkipped > g_base.tellSkipped) g_skipped = true, Send(Word::kSkipped);
    if (!g_bodyRan && TallyNow().bodies > 0) g_bodyRan = true, Send(Word::kBodyRan);
    if (!g_ended && ReadView().ended) g_ended = true, Send(Word::kEnded);
}

// A thrown thing that lies still and has met nothing will not end: said at once.
void RestTick() {
    if (!g_thrown || g_cancelled || g_bodyRan) return;
    void* const thing = ReadView().actor;
    Vec at{};
    if (!thing || !E::TryGetActorLocation(thing, at)) return;
    const uint64_t now = ::GetTickCount64();
    if (!g_restSince || Dist(at, g_restAt) > kRestCm) {
        g_restAt = at;
        g_restSince = now;
    } else if (now - g_restSince >= kRestMs) {
        g_thrown = false;
        NotDone(Why::AtRest);
    }
}

// A few ticks after the question, so a posted destroy is applied.
void AnswerCopy() {
    if (!g_asked || ++g_asked <= kCloseTicks) return;
    g_asked = 0;
    Send(Word::kCopy, ReadView().actor ? 1u : 0u);
}

// The third player: guarded before it answers for the mine, then what it has of it, and at the close what reached it.
void JoinerTick() {
    Word w;
    int slot = 0;
    uint32_t v = 0;
    while (NextWord(w, slot, v)) {
        if (slot != 0) continue;
        if (w == Word::kAct) g_eid = v;
        if (w == Word::kClose) g_closing = 1;
        if (w == Word::kDone) {
            g_over = true;
            GuardPut();
            HealthRestore();
        }
    }
    if (g_over || !g_eid) return;
    if (!g_guarded) {
        if (WatchRefused()) {
            g_over = true;
            return Send(Word::kInvalid, static_cast<uint32_t>(Why::NoWatch));
        }
        if (!Me() || !WatchesLive()) return;
        g_guarded = true;
        GuardHold();
        HealthSave();
    }
    if (!g_have && Mirror(g_eid)) g_have = true, Send(Word::kHave);
}

void CloseTick() {
    if (!g_closing || ++g_closing <= kCloseTicks) return;
    g_closing = 0;
    Send(Word::kBlasts, (Applied() - g_appliedBase) | (Mirror(g_eid) ? 0u : kGone));
}

}  // namespace

void GuestTick() {
    if (!g_baselined) {
        g_baselined = true;
        g_appliedBase = Applied();
    }
    if (ModeNow() == Mode::JoinArmed && LocalSlot() != 1) {
        JoinerTick();
        CloseTick();
        return;
    }
    ReadWords();
    CloseTick();
    if (g_over) return;
    if (!g_saidWorld) {
        if (!coop::join_membership_sweep::HasLoadTailQuiesced()) return;
        if (WatchRefused()) {
            g_over = true;
            return Send(Word::kInvalid, static_cast<uint32_t>(Why::NoWatch));
        }
        if (!Me() || !WatchesLive()) return;
        g_saidWorld = true;
        Send(Word::kWorld);
    }
    if (!g_open) return;
    ReadView();  // every tick, so a hand's own actor is left out while it is one
    Advance();
    ImpostorGuestTick();
    Report();
    RestTick();
    AnswerCopy();
}

void ResetGuest() {
    ImpostorGuestReset();
    g_step = Step::Idle;
    g_leg = Leg::Flare;
    g_open = g_saidWorld = g_over = g_baselined = g_thrown = false;
    g_restSince = 0;
    g_cancelled = g_told = g_skipped = g_bodyRan = g_ended = g_have = g_guarded = false;
    g_eid = g_appliedBase = 0;
    g_closing = g_asked = 0;
    g_since = 0;
}

}  // namespace coop::dev::self_end_drill::detail
