// coop/dev/kerfur_colour_drill_host.cpp -- see coop/dev/kerfur_colour_drill.h: the host's legs, each the start of the
// next, so they read bottom to top. The waits under them are kerfur_colour_drill_steps.

#include "kerfur_colour_drill_steps.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/npc_sync.h"
#include "coop/dev/drill_props.h"
#include "coop/dev/set_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_kerfur_colour.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_pawn.h"

namespace coop::dev::kerfur_colour_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace K  = ue_wrap::kerfur;
namespace CC = ue_wrap::component_calls;
namespace DP = coop::dev::drill_props;
namespace AH = coop::prop_act_host;
namespace ST = coop::prop_act_state;
namespace S  = coop::dev::kerfur_colour_drill::detail::steps;
using coop::net::PropActReason;
using S::kGuest;
using ue_wrap::CachedObjRef;

constexpr uint8_t  kKind = coop::prop_act_kerfur_colour::kStateKind;
constexpr int32_t  kFaceType = 1;            // a face the class default is not

CachedObjRef g_omega, g_boxA, g_boxB, g_boxFar, g_creature, g_gamerBox, g_gamer, g_dressed, g_offBox, g_robot;
uint32_t g_snapMark = 0, g_grants = 0, g_answers = 0, g_born = 0;
// The guest's pick that runs: what is picked, the leg that judges it and the step after.
CachedObjRef* g_picked = nullptr;
Leg g_pickLeg = Leg::Count;
S::Then g_afterPick = nullptr;
uint32_t g_keptHsv = 0, g_keptPaint = 0, g_offEid = 0;

// ---- the end ----

void Finish() {
    Pass("brain off; colour after the host's pick, on the creature, after a turn-off, after the guest's pick and after a "
         "rejoin; the coloured Kerfus after both picks and the rejoin; the gamer's paint moves; "
         "a pick out of bounds and one from too far refused; looks live and after a "
         "rejoin; a copy's end takes its face");
}

void EndMurder() {
    void* const omega = g_dressed.Get();
    uint32_t eid = 0;
    if (!S::EidOf(omega, eid) || !E::DestroyActor(omega)) return Invalid("the murder kerfur was not ended");
    Send(Word::kGone, eid);
    S::AwaitOk(Leg::Gone, &Finish);
}

void JudgeEnd() {
    Send(Word::kEnd, g_offEid);
    S::AwaitOk(Leg::End, &EndMurder);
}

// ---- the turn-off ----

void JudgeOffBox() { S::JudgeColour(Leg::OffBox, g_offBox.Get(), &JudgeEnd); }

bool OffTold() {
    uint32_t eid = 0;
    return S::EidOf(g_offBox.Get(), eid) && ST::Read().born > g_born && ST::dev::ToldOf(eid, kKind) > 0;
}

void AwaitOffTold() { S::Until("the turned-off box's colour told", &OffTold, &JudgeOffBox); }

void TurnOff() {
    void* const creature = g_creature.Get();
    if (!S::EidOf(creature, g_offEid)) return Invalid("the kerfur is gone before its turn-off");
    S::MarkLive(kColBox);
    g_born = ST::Read().born;
    if (!DP::TurnOffKerfur(creature)) return Invalid("the dropKerfurProp call did not dispatch");
    S::AwaitNew(g_offBox, "the box the turn-off made", &AwaitOffTold);
}

// ---- after the rejoin ----

void JudgeJoinedLooks() { S::JudgeLooks(Leg::JoinedLooks, g_dressed.Get(), &TurnOff); }
void JudgeJoinedRobot() { S::JudgeColour(Leg::JoinedRobot, g_robot.Get(), &JudgeJoinedLooks); }
void JudgeJoinedBox() { S::JudgeColour(Leg::JoinedBox, g_boxB.Get(), &JudgeJoinedRobot); }
void JudgeJoinedCreature() { S::JudgeColour(Leg::JoinedCreature, g_creature.Get(), &JudgeJoinedBox); }

bool JoinedSent() {
    return S::LooksSent(g_creature.Get()) && S::LooksSent(g_dressed.Get()) && ST::SnapshotSentOf(kKind) > g_snapMark;
}

void AwaitJoined() { S::Until("the joiner's looks and colour states sent", &JoinedSent, &JudgeJoinedCreature); }

bool GuestReturned() { return S::Back() && S::GuestIn(); }

bool GuestGone() {
    if (Sess()->connected()) return false;
    S::ForgetSent();
    g_snapMark = ST::SnapshotSentOf(kKind);
    return true;
}

void AwaitReturn() {
    S::Until("the second life and the end of its join", &GuestReturned, &AwaitJoined, S::kRejoinBoundMs);
}

void SendAway() {
    Send(Word::kLeave);
    S::Until("the guest's leaving", &GuestGone, &AwaitReturn);
}

// ---- the looks ----

// The show arm: noon, the kerfurs kept where they stand, and both players look at the coloured one, which holds a disc.
void Show() {
    for (CachedObjRef* ref : {&g_omega, &g_creature, &g_gamer})
        if (void* const kerfur = ref->Get()) ue_wrap::puppet::DisableMovementTick(kerfur);
    uint32_t eid = 0;
    if (!S::EidOf(g_creature.Get(), eid) || !coop::dev::set_clock::ApplyTimeFraction(0.5f))
        return Invalid("the picture could not be set");
    void* const me = Me();
    if (!me || !HoldNew(me, kDisc) || !K::RunActionName(g_creature.Get(), me, L"take_object") ||
        !K::HeldObject(g_creature.Get()))
        return Invalid("the coloured kerfur took no disc for the picture");
    Send(Word::kShow, eid);
    StandForPicture(g_creature.Get());
}

void AfterLooks() { return ShowArm() ? Show() : SendAway(); }

void JudgeLiveLooks() { S::JudgeLooks(Leg::Looks, g_dressed.Get(), &AfterLooks); }

// The host's Omega is made sentient, given another face and the spooky one, and starts the murder mode. Its movement
// is off first: that mode walks to the host and hurts it.
void Dress() {
    void* const omega = g_dressed.Get();
    if (!omega) return Invalid("the dressed Omega is gone");
    ue_wrap::puppet::DisableMovementTick(omega);
    // Each field, then the graph's own function for it.
    bool ran = ue_wrap::field_io::WriteBoolProperty(omega, L"sentient", true) && K::ShowSentient(omega);
    ran = ue_wrap::field_io::WriteIntProperty(omega, L"type", kFaceType) && K::DestroyFace(omega) &&
          K::MakeFace(omega) && ran;
    ran = ue_wrap::field_io::WriteBoolProperty(omega, L"isSpooky", true) && CC::CallParamlessNamed(omega, L"setFace") &&
          ran;
    ran = CC::CallParamlessNamed(omega, L"startKill") && ran;
    uint32_t looks = 0;
    constexpr uint32_t kAll = kSentientBit | kSpookyBit | kKillBit | kKillMeshBit | kGlowBit | kCameraBit;
    if (!ran || !ReadLooks(omega, looks) || (looks & kAll) != kAll ||
        ((looks >> 8) & 255u) != static_cast<uint32_t>(kFaceType))
        return Invalid("the host's Omega does not show what was set: %s", LooksText(looks).c_str());
    S::AwaitLooks(g_dressed, "the dressed Omega's looks sent", &JudgeLiveLooks);
}

void SpawnDressed() {
    void* const omega = S::Spawn(kOmega, 600.f, -200.f);
    if (!omega) return Invalid("the Omega to dress did not spawn");
    g_dressed.Set(omega);
    S::AwaitEid(g_dressed, "the dressed Omega's element id", &Dress);
}

// ---- a pick, the guest's or the host's ----

void JudgeGuestPick() {
    if (AH::AnsweredFor(kGuest, PropActReason::Granted) <= g_grants)
        return Fail("%s: the host refused it", LegName(g_pickLeg));
    uint32_t hsv = 0;
    ue_wrap::FLinearColor paint{};
    if (!ReadColour(g_picked->Get(), hsv, paint)) return Invalid("%s: the host's does not read", LegName(g_pickLeg));
    if (!SameColour(hsv, PackPaint(paint), hsv, PackPaint(kGuestColour)))
        return Fail("%s: host %s, guest asked for paint %.2f,%.2f,%.2f", LegName(g_pickLeg),
                    ColourText(hsv, PackPaint(paint)).c_str(), static_cast<double>(kGuestColour.R),
                    static_cast<double>(kGuestColour.G), static_cast<double>(kGuestColour.B));
    S::JudgeColour(g_pickLeg, g_picked->Get(), g_afterPick);
}

bool PickAnswered() { return S::PickSaid() && AH::AnsweredTotal(kGuest) > g_answers; }

void GuestPicks(CachedObjRef& target, Leg leg, S::Then then) {
    g_picked = &target;
    g_pickLeg = leg;
    g_afterPick = then;
    uint32_t eid = 0;
    if (!S::EidOf(target.Get(), eid)) return Invalid("%s: it is gone before the pick", LegName(leg));
    g_grants = AH::AnsweredFor(kGuest, PropActReason::Granted);
    g_answers = AH::AnsweredTotal(kGuest);
    S::ExpectPick();
    Send(Word::kPick, eid);
    S::Until("the guest's pick asked and answered", &PickAnswered, &JudgeGuestPick);
}

void HostPicks(CachedObjRef& target, Leg leg, S::Then then) {
    uint32_t eid = 0;
    if (!S::EidOf(target.Get(), eid)) return Invalid("%s: it is gone before the pick", LegName(leg));
    const uint32_t told = ST::dev::ToldOf(eid, kKind);
    if (!PickColour(target.Get(), kHostColour)) return Invalid("the colour pick did not dispatch");
    // The pick's POST tells the state in the same call: untold now is untold for good.
    if (ST::dev::ToldOf(eid, kKind) <= told) return Fail("%s: the host told no colour", LegName(leg));
    S::JudgeColour(leg, target.Get(), then);
}

// ---- the coloured Kerfus ----

void PickRobotGuest() { GuestPicks(g_robot, Leg::RobotGuestPick, &SpawnDressed); }
void PickRobotHost() { HostPicks(g_robot, Leg::RobotHostPick, &PickRobotGuest); }

void SpawnRobot() {
    void* const body = S::GuestBody();
    void* const robot = body ? S::Spawn(kRobot, 0.f, 150.f, body) : nullptr;
    if (!robot) return Invalid("the coloured Kerfus did not spawn");
    g_robot.Set(robot);
    S::AwaitEid(g_robot, "the coloured Kerfus' element id", &PickRobotHost);
}

// ---- the refused picks ----

bool Kept(void* box) {
    uint32_t hsv = 0;
    ue_wrap::FLinearColor paint{};
    return ReadColour(box, hsv, paint) && SameColour(hsv, PackPaint(paint), g_keptHsv, g_keptPaint);
}

bool RefusalCame() {
    if (AH::AnsweredFor(kGuest, PropActReason::Granted) > g_grants) {
        Fail("a pick that must be refused was granted");
        return false;
    }
    return S::Refused() >= 0;
}

// Takes the box's colour as it stands, asks the guest for a pick the host must refuse, and waits for the refusal.
void AskRefused(Word word, void* box, const char* what, S::Then then) {
    uint32_t eid = 0;
    ue_wrap::FLinearColor paint{};
    if (!S::EidOf(box, eid) || !ReadColour(box, g_keptHsv, paint)) return Invalid("%s: the box did not read", what);
    g_keptPaint = PackPaint(paint);
    g_grants = AH::AnsweredFor(kGuest, PropActReason::Granted);
    S::ExpectRefusal();
    Send(word, eid);
    S::Until(what, &RefusalCame, then);
}

void CheckFar() {
    if (S::Refused() != static_cast<int>(PropActReason::Reach))
        return Fail("a pick from too far: refused for reason %d, not reach", S::Refused());
    if (!Kept(g_boxFar.Get())) return Fail("a pick from too far: the host's box did not keep its colour");
    SpawnRobot();
}

void PickFar() {
    AskRefused(Word::kPickFar, g_boxFar.Get(), "the refusal of a pick from too far", &CheckFar);
}

void CheckBad() {
    if (S::Refused() != static_cast<int>(PropActReason::WrongFamily))
        return Fail("a pick out of bounds: refused for reason %d, not the colour", S::Refused());
    if (!Kept(g_boxB.Get())) return Fail("a pick out of bounds: the host's box did not keep its colour");
    void* const far = S::Spawn(kColBox, 1800.f, 0.f);
    if (!far) return Invalid("the far box did not spawn");
    g_boxFar.Set(far);
    S::AwaitEid(g_boxFar, "the far box's element id", &PickFar);
}

void PickBad() {
    AskRefused(Word::kPickBad, g_boxB.Get(), "the refusal of a pick out of bounds", &CheckBad);
}

// ---- the creatures ----

void PickGuest() { GuestPicks(g_boxB, Leg::GuestPick, &PickBad); }

void AskGamer() { S::Act(Word::kGamer, g_gamer.Get(), Leg::Gamer, &PickGuest); }

void PressGamer() {
    void* const box = g_gamerBox.Get();
    if (!box) return Invalid("the gamer box is gone before its press");
    S::MarkLive(kGamerCreature);
    if (!PressTurnOn(box)) return Invalid("the press of the gamer box did not dispatch");
    S::AwaitNew(g_gamer, "the creature the gamer box's press made", &AskGamer);
}

void SpawnGamerBox() {
    void* const box = S::Spawn(kGamerBox, 400.f, 350.f);
    if (!box) return Invalid("the gamer box did not spawn");
    g_gamerBox.Set(box);
    S::AwaitEid(g_gamerBox, "the gamer box's element id", &PressGamer);
}

void JudgeCreature() { S::JudgeColour(Leg::Creature, g_creature.Get(), &SpawnGamerBox); }

void AwaitCreatureLooks() { S::AwaitLooks(g_creature, "the creature's looks sent", &JudgeCreature); }

void PressBoxA() {
    void* const box = g_boxA.Get();
    if (!box) return Invalid("box A is gone before its press");
    S::MarkLive(kColCreature);
    if (!PressTurnOn(box)) return Invalid("the press of box A did not dispatch");
    S::AwaitNew(g_creature, "the creature box A's press made", &AwaitCreatureLooks);
}

// ---- the boxes ----

void PickHost() { HostPicks(g_boxA, Leg::HostPick, &PressBoxA); }

bool BoxIds() {
    uint32_t a = 0, b = 0;
    return S::EidOf(g_boxA.Get(), a) && S::EidOf(g_boxB.Get(), b);
}

// Box A before the host, box B within the guest's reach.
void SpawnBoxes() {
    void* const body = S::GuestBody();
    void* const a = S::Spawn(kColBox, 400.f, 150.f);
    void* const b = a && body ? S::Spawn(kColBox, 150.f, 0.f, body) : nullptr;
    if (!b) return Invalid("a free-colour box did not spawn");
    g_boxA.Set(a);
    g_boxB.Set(b);
    S::Until("the two boxes' element ids", &BoxIds, &PickHost);
}

// ---- brain off ----

void AskBrain() {
    if (HeldArm()) return HeldBegin(g_omega.Get());
    if (StrikeArm()) return StrikeBegin(g_omega.Get());
    S::Act(Word::kBrain, g_omega.Get(), Leg::Brain, &SpawnBoxes);
}

// Before the first act: the guest's world is up and its join is over, and this host's world has settled.
void Begin() {
    coop::npc_sync::DevSpawnRefs refs;
    if (!S::Ready() || !S::GuestIn() || !Me() || !coop::npc_sync::GetDevSpawnRefs(refs) || !AwardWatchLive()) return;
    void* const omega = S::Spawn(kOmega, 400.f, 0.f);
    if (!omega) return Invalid("the brain-off Omega did not spawn");
    g_omega.Set(omega);
    S::AwaitEid(g_omega, "the brain-off Omega's element id", &AskBrain);
}

}  // namespace

void InstallHost() { steps::Listen(); }

void HostTick() { return AloneArm() ? AloneBegin() : steps::Run(&Begin); }

void ResetHost() {
    steps::Reset();
    for (CachedObjRef* ref : {&g_omega, &g_boxA, &g_boxB, &g_boxFar, &g_creature, &g_gamerBox, &g_gamer, &g_dressed,
                              &g_offBox, &g_robot})
        ref->Reset();
    g_picked = nullptr;
    g_pickLeg = Leg::Count;
    g_afterPick = nullptr;
}

}  // namespace coop::dev::kerfur_colour_drill::detail
