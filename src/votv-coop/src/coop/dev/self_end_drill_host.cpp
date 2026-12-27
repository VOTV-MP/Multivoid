// coop/dev/self_end_drill_host.cpp -- see coop/dev/self_end_drill.h: the host's legs of `run` and `reds`. It begins a
// leg on both peers (with the leg's red), lays what the host lays, tells the guest to act, and takes the judge's ruling.
// In `run` the first FAIL ends the drill; in `reds` each leg must fail on its own line. An INVALID leg is named at the
// end and the legs after it still run. A bound only ever says INVALID.

#include "self_end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/remote_prop.h"
#include "coop/props/self_end.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <string>
#include <vector>

namespace coop::dev::self_end_drill::detail {

namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace RV = coop::rig_verdict;
namespace SE = coop::self_end;
namespace WD = coop::remote_prop::dev;

constexpr int      kGuest = 1;            // the guest's slot
constexpr uint64_t kStepBoundMs = 90000;
constexpr uint64_t kWalkBoundMs = 300000;  // the join, and a leg with a walk
constexpr float    kMineAheadCm = 400.f;  // the mine lies this far ahead of its walker
constexpr float    kMineRoomCm = 1100.f;  // and the walk ends 6 m past it
constexpr float    kForgedCm = 1500.f;    // the lithium of the forged contact, on dry ground far from the players
constexpr float    kEveryS = 3.f;         // the drill's impostor ticks

struct Planned {
    Leg   leg;
    Red   red;
    Fault expect;  // a red's own FAIL
};

enum class Step : uint8_t { World, Ready, Setup, Eid, GuestThing, Away, Judge, Close };

Step        g_step = Step::World;
const char* g_what = "the guest's world";
uint64_t    g_since = 0;
bool        g_guestWorld = false, g_away = false, g_watched = false;
Said        g_said;
Looks       g_looks;
Counts      g_base;
std::vector<Planned>     g_plan;
size_t      g_at = 0;
ue_wrap::CachedObjRef    g_laid;
uint32_t    g_eid = 0, g_expected = 0;
std::string g_invalid, g_passed;
int         g_fell = 0;

const char* RedName(Red red) {
    switch (red) {
    case Red::LocalEnd: return "local_end";
    case Red::NoTell:   return "no_tell";
    case Red::NoRun:    return "no_run";
    case Red::NoAsk:    return "no_ask";
    case Red::WhoOff:   return "who_off";
    default:            return "none";
    }
}

void Go(Step step, const char* what) {
    g_step = step;
    g_what = what;
    g_since = ::GetTickCount64();
}

const Planned& Now() { return g_plan[g_at]; }

bool ImpostorLeg() { return Now().leg == Leg::Near || Now().leg == Leg::Far; }

bool Blasts(Leg leg) {
    return leg != Leg::Near && leg != Leg::Far && leg != Leg::Forged && leg != Leg::Close;
}

bool Walks(Leg leg) { return leg == Leg::Lithium || leg == Leg::Mine || leg == Leg::Near || leg == Leg::Far; }

void Plan() {
    g_plan.clear();
    if (ModeNow() == Mode::Reds) {
        g_plan = {{Leg::Forged, Red::WhoOff, Fault::Stranger},  {Leg::Flare, Red::LocalEnd, Fault::Removed},
                  {Leg::Flare, Red::NoTell, Fault::NeverTold},  {Leg::Comet, Red::NoRun, Fault::NotRun},
                  {Leg::Mine, Red::LocalEnd, Fault::Removed},   {Leg::Near, Red::NoAsk, Fault::BeforeEyes}};
        return;
    }
    // The forged contact first: its lithium needs a floor the blasts have not strewn with props. The comet before the
    // lithium: it is thrown from the flares' dry ground, not from the lithium's water.
    for (const Leg leg : {Leg::Forged, Leg::Flare, Leg::Comet, Leg::Wall, Leg::Lithium, Leg::Mine, Leg::Near,
                          Leg::Far, Leg::Close})
        g_plan.push_back({leg, Red::None, Fault::None});
}

void BeginLeg() {
    const Planned p = Now();
    g_said = Said{};
    g_looks = Looks{};
    g_away = g_watched = false;
    g_laid.Reset();
    g_eid = 0;
    if (p.leg == Leg::Close) {
        Send(Word::kClose);
        return Go(Step::Close, "the guest's echo of the close");
    }
    SE::dev::SetRed(p.red);
    GuardHold();
    HealthSave();
    BeginView(KindOf(p.leg));
    WD::WatchWireDestroys(kGuest, EL::kInvalidId, EL::kInvalidId);
    g_base = SE::CountsNow();
    UE_LOGI("[SELF-END] host: leg %s begins (red %s)", Name(p.leg), RedName(p.red));
    Send(Word::kLeg, static_cast<uint32_t>(p.leg) | (static_cast<uint32_t>(p.red) << 8));
    Go(Step::Ready, "the guest's ready word");
}

void Done();

void NextLeg() {
    ++g_at;
    if (g_at >= g_plan.size()) return Done();
    BeginLeg();
}

void LegOver() {
    CancelAct();
    SE::dev::SetRed(Red::None);
    DestroyView();
    CloseView();
    Send(Word::kLegOver);
    HealthRestore();
    NextLeg();
}

void Done() {
    CalendarRestore();
    GuardPut();
    if (!g_invalid.empty()) return Finish(RV::Outcome::Invalid, g_invalid);
    if (ModeNow() == Mode::Reds)
        return Finish(RV::Outcome::Pass, "reds " + std::to_string(g_fell) + " of " + std::to_string(g_plan.size()) +
                                             " fell");
    Finish(RV::Outcome::Pass, g_passed + "passed");
}

void Fail(const std::string& why) {
    CalendarRestore();
    GuardPut();
    Finish(RV::Outcome::Fail, why);
}

void Take(const Ruling& r) {
    const Planned p = Now();
    const std::string leg = Name(p.leg);
    const bool reds = ModeNow() == Mode::Reds;
    UE_LOGI("[SELF-END] host: leg %s: %s", leg.c_str(), r.text.c_str());
    if (r.state == Ruling::Invalid) {
        if (!g_invalid.empty()) g_invalid += "; ";
        g_invalid += leg + ": " + r.text;
        if (Blasts(p.leg)) g_expected += static_cast<uint32_t>(TallyNow().captures);
        return LegOver();
    }
    if (reds) {
        const std::string red = leg + " red " + RedName(p.red);
        if (r.state == Ruling::Pass) return Fail(red + " passed, so the drill cannot see the broken half");
        if (r.fault != p.expect) return Fail(red + " failed on '" + r.text + "', not on '" + Text(p.expect) + "'");
        ++g_fell;
        return LegOver();
    }
    if (r.state == Ruling::Fail) return Fail(leg + ": " + r.text);
    // Which copy won the wall's race, and from how far the far impostor was looked at.
    g_passed += leg + (p.leg == Leg::Wall || p.leg == Leg::Far ? " (" + r.text + ")" : "") + ", ";
    if (Blasts(p.leg)) ++g_expected;
    LegOver();
}

void Lacked(const std::string& what) {
    Ruling r;
    r.state = Ruling::Invalid;
    r.text = what;
    Take(r);
}

void ReadWords() {
    Word w;
    int slot = 0;
    uint32_t v = 0;
    while (NextWord(w, slot, v)) {
        if (slot != kGuest) continue;
        // What comes before the leg's ready word was said in the leg before; the close has no ready word.
        if (w == Word::kWorld) g_guestWorld = true;
        else if (w == Word::kInvalid && v == static_cast<uint32_t>(Why::NoWatch))
            Finish(RV::Outcome::Invalid, std::string("guest: ") + Text(Why::NoWatch));
        else if (g_said.ready || w == Word::kReady || w == Word::kEcho) Hear(g_said, w, v);
    }
}

void Begin() {
    coop::net::Session* const s = Sess();
    if (WatchRefused()) return Finish(RV::Outcome::Invalid, std::string("host: ") + Text(Why::NoWatch));
    if (!s->IsSlotWorldReady(kGuest)) return;
    if (!g_since) Go(Step::World, "the guest's world word, the end of the join, the host's settle and the watch");
    if (!g_guestWorld || !coop::prop_snapshot::IsBracketClosed(kGuest) ||
        coop::join_window_baseline::IsLateWindowOpen(kGuest) || !coop::host_world_settle::Settled() || !Me() ||
        !WatchesLive())
        return;
    CalendarForce();
    Plan();
    g_at = 0;
    BeginLeg();
}

bool Laid(void* thing) {
    g_laid.Set(thing);
    return thing != nullptr;
}

void Setup() {
    const Leg leg = Now().leg;
    switch (leg) {
    case Leg::Mine:
        if (!Laid(LayAhead(PuppetOf(kGuest), Kind::Mine, kMineAheadCm, kMineRoomCm)))
            return Lacked("no clear floor ahead of the guest for the mine");
        return Go(Step::Eid, "the mine's element id");
    case Leg::Forged:
        if (!Laid(LayAhead(Me(), Kind::Lithium, kForgedCm, kForgedCm)))
            return Lacked("no clear floor 15 m from the host for the lithium");
        return Go(Step::Eid, "the lithium's element id");
    case Leg::Near:
    case Leg::Far: {
        void* const puppet = PuppetOf(kGuest);
        void* const me = Me();
        Vec a{}, b{};
        if (!g_said.apart || !puppet || !me || !E::TryGetActorLocation(puppet, a) || !E::TryGetActorLocation(me, b) ||
            Dist(a, b) < kApartCm)
            return;
        if (!Laid(LayImpostor(puppet))) return Lacked("no floor beside the guest for the impostor");
        return Go(Step::Eid, "the impostor's element id");
    }
    default:
        Send(Word::kAct, 0);
        return Go(Step::Judge, "the leg's end");
    }
}

void Judging() {
    const Planned p = Now();
    LegRead read;
    read.leg = p.leg;
    read.red = p.red;
    read.base = g_base;
    read.view = ReadView();
    if (!g_watched && read.view.eid) {  // the guest's removals of a thrown thing are counted from here
        g_watched = true;
        g_eid = read.view.eid;
        WD::WatchWireDestroys(kGuest, static_cast<EL::ElementId>(g_eid), EL::kInvalidId);
    }
    read.wire = g_watched ? WD::WireDestroysNaming(static_cast<EL::ElementId>(g_eid)) : 0u;
    read.awayPhase = g_away;
    if (Blasts(p.leg)) HostLooks(read, g_said, g_looks);
    const Ruling r = Judge(read, g_said);
    if (r.state == Ruling::Open) return;
    if (p.leg == Leg::Far && !g_away && r.state == Ruling::Pass) {
        UE_LOGI("[SELF-END] host: leg impostor far: %s; the guest looks away", r.text.c_str());
        HoldTick(read.view.actor);
        g_away = true;
        Send(Word::kLookAway);
        return Go(Step::Away, "the guest's copy no longer rendered");
    }
    Take(r);
}

void Advance() {
    if (g_step == Step::World) return Begin();
    if (g_step == Step::Close) {
        if (!g_said.echo) return;
        if (TotalCaptures() != g_expected)
            return Fail("close: a second blast: " + std::to_string(TotalCaptures()) + " captures for " +
                        std::to_string(g_expected) + " blasting things");
        g_passed += "close, ";
        return NextLeg();
    }
    if (ImpostorLeg()) AimSky();  // the host never renders the impostor
    if (g_said.invalid) {
        const Why why = static_cast<Why>(g_said.why);
        const uint32_t n = g_said.noStand;
        const FarSearch search{0, static_cast<int>(n & 0x7Fu), static_cast<int>((n >> 7) & 0x7Fu),
                               static_cast<int>((n >> 14) & 0x7Fu)};
        return Lacked("guest: " + (why == Why::NoView ? Refused(search) : std::string(Text(why))));
    }
    switch (g_step) {
    case Step::Ready:
        if (g_said.ready) Go(Step::Setup, "the leg's thing, and the guest 60 m off");
        return;
    case Step::Setup:
        return Setup();
    case Step::Eid: {
        void* const thing = g_laid.Get();
        if (!thing) return Lacked("the thing the host laid was gone before the guest acted");
        const EL::ElementId eid = EL::Registry::Get().EidForActor(thing);
        if (eid == EL::kInvalidId) return;
        g_eid = static_cast<uint32_t>(eid);
        g_watched = true;
        WD::WatchWireDestroys(kGuest, eid, EL::kInvalidId);
        ReadView();
        Send(Word::kAct, g_eid);
        if (ImpostorLeg()) return Go(Step::GuestThing, "the guest's copy of the impostor, and its look at it");
        return Go(Step::Judge, "the leg's end");
    }
    case Step::GuestThing:
        if (Now().leg == Leg::Near ? !g_said.have : !g_said.looking) return;
        if (!SetTickEvery(g_laid.Get(), kEveryS)) return Lacked("the impostor's tick could not be set");
        return Go(Step::Judge, "the answer to the host's question");
    case Step::Away:
        if (!g_said.away) return;
        g_base = SE::CountsNow();
        if (!SetTickEvery(g_laid.Get(), kEveryS)) return Lacked("the impostor's tick could not be set");
        return Go(Step::Judge, "the impostor's end");
    case Step::Judge:
        return Judging();
    default:
        return;
    }
}

}  // namespace

void HostTick() {
    ReadWords();
    if (Ended()) return;
    Advance();
    if (Ended() || !g_since) return;
    const uint64_t bound = g_step == Step::World || Walks(Now().leg) ? kWalkBoundMs : kStepBoundMs;
    if (::GetTickCount64() - g_since <= bound) return;
    const std::string missed = std::string(g_what) + " did not come";
    if (g_step == Step::World) return Finish(RV::Outcome::Invalid, missed);
    if (g_step == Step::Close) {
        CalendarRestore();
        GuardPut();
        return Finish(RV::Outcome::Invalid, "close: " + missed);
    }
    Lacked(missed);
}

void ResetHost() {
    g_step = Step::World;
    g_what = "the guest's world";
    g_since = 0;
    g_guestWorld = g_away = g_watched = false;
    g_said = Said{};
    g_looks = Looks{};
    g_base = Counts{};
    g_plan.clear();
    g_at = 0;
    g_laid.Reset();
    g_eid = g_expected = 0;
    g_invalid.clear();
    g_passed.clear();
    g_fell = 0;
}

}  // namespace coop::dev::self_end_drill::detail
