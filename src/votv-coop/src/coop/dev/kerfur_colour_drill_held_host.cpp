// coop/dev/kerfur_colour_drill_held_host.cpp -- see coop/dev/kerfur_colour_drill.h: the held arm's host legs, what a
// kerfur Omega holds on both peers. Each is the start of the next, so they read bottom to top; the guest judges its
// copy in kerfur_colour_drill_held_guest. The host presses by the game's own action and puts the kerfur beside the
// guest before each of the guest's presses, whose reach is judged from it.

#include "kerfur_colour_drill_steps.h"  // co-located private header (src tree, not include/)

#include "coop/creatures/kerfur_command.h"  // RunsFor
#include "coop/creatures/served_player.h"
#include "coop/dev/drill_packs.h"  // kBoxClass
#include "coop/net/session.h"
#include "coop/props/hand_give.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <string>
#include <vector>

namespace coop::dev::kerfur_colour_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace K  = ue_wrap::kerfur;
namespace R  = ue_wrap::reflection;
namespace I  = ue_wrap::inventory;
namespace KC = coop::kerfur_command;
namespace S  = coop::dev::kerfur_colour_drill::detail::steps;
using ue_wrap::CachedObjRef;
using ue_wrap::FVector;

constexpr float kMoveCm = 400.f;

CachedObjRef g_omega;
uint32_t     g_eid = 0;          // of the prop the kerfur holds, or held last
uint32_t     g_runs = 0;         // the guest's commands the host had run before a press
std::vector<void*> g_before;     // the items standing before the act that makes one
std::wstring g_class;            // what the kerfur held before the guest's take back
Item         g_item = Item::Box; // the round's
void*        g_handPawn = nullptr;  // the host's hand item and its save's hand slot before a take back
I::EquipRecord g_hand;

void* Held() { return K::HeldObject(g_omega.Get()); }

void* HandOf(void* me) {
    E::MainPlayerGrabState hands{};
    return E::ReadMainPlayerGrabState(me, hands) ? hands.holdingActor : nullptr;
}

bool Press(void* me) { return K::RunActionName(g_omega.Get(), me, L"take_object"); }

bool PlaceBeside() { return S::PutBesideGuest(g_omega.Get()); }

bool ServesGuest() { return coop::served_player::ServedSlot(g_omega.Get()) == S::kGuest; }

// The kerfur holds a prop with an element id, and every look of it is sent; that id is noted.
bool HeldSent() {
    void* const held = Held();
    return held && S::EidOf(held, g_eid) && S::LooksSent(g_omega.Get());
}

bool NothingSent() { return !Held() && S::LooksSent(g_omega.Get()); }

// The word's prop, then the act or judge on it.
void Tell(Word word, uint32_t value = 0) {
    Send(Word::kEid, g_eid);
    Send(word, value);
}

void Stage(Item item, S::Then then) {
    Send(Word::kStage, static_cast<uint32_t>(item));
    S::AwaitOk(Leg::Staged, then);
}

// ---- the guest's presses ----

// The kerfur took what the guest gave, or the host ran the command and left the kerfur empty.
bool Taken() {
    if (Held()) return S::EidOf(Held(), g_eid);
    if (KC::RunsFor(S::kGuest) > g_runs) Fail("the host refused the guest's give");
    return false;
}

void PressGive(S::Then then) {
    if (!PlaceBeside()) return Invalid("the kerfur was not put beside the guest");
    g_runs = KC::RunsFor(S::kGuest);
    Send(Word::kPress);
    S::Until("the host's take of the guest's item", &Taken, then);
}

// The host dropped what the kerfur held, its new prop has an id, and its give has gone.
bool Returned() {
    if (KC::RunsFor(S::kGuest) <= g_runs) return false;
    if (Held()) {
        Fail("the host refused the guest's take back of the %ls", g_class.c_str());
        return false;
    }
    if (coop::hand_give::dev::Waiting()) return false;
    const std::vector<void*> born = NewLoose(g_class.c_str(), g_before);
    if (born.size() > 1) Fail("the take back left %zu new %ls, not one", born.size(), g_class.c_str());
    return born.size() == 1 && S::EidOf(born[0], g_eid);
}

void PressBack(S::Then then) {
    if (!Held()) return Invalid("the kerfur holds nothing before the guest's take back");
    if (!PlaceBeside()) return Invalid("the kerfur was not put beside the guest");
    g_runs = KC::RunsFor(S::kGuest);
    g_class = R::ClassNameOf(Held());
    g_before = Live(g_class.c_str());
    Send(Word::kPress);
    S::Until("the host's return of what the kerfur holds", &Returned, then);
}

// ---- a box with a disc in it, and a food, through a second kerfur ----

void Finish() {
    Pass("the copy held the host's disc, moved with it, held it after a rejoin and let it go at the take back; a "
         "guest's marked disc went in and came back; the host's press took in one call; the kerfur's end left one disc "
         "on both; a filled box and a cheese went through the kerfur into the guest's inventory");
}

void StageRound();

void NextRound() {
    if (ObjectAt(g_eid)) return Fail("the guest has the item in its inventory and the host's still stands");
    if (g_item == Item::Food) return Finish();
    g_item = Item::Food;
    StageRound();
}

void JudgePocket() {
    Tell(Word::kPocketed, static_cast<uint32_t>(g_item));
    S::AwaitOk(Leg::Pocketed, &NextRound);
}

void BackRound() { PressBack(&JudgePocket); }
void StageOther() { Stage(Item::Disc, &BackRound); }

void JudgeRoundTaken() {
    const std::wstring held = R::ClassNameOf(Held());
    const wchar_t* const want = g_item == Item::Box ? coop::dev::drill_packs::kBoxClass : kFood;
    if (held != want) return Fail("the kerfur holds a %ls, not the %ls the guest gave", held.c_str(), want);
    StageOther();
}

void AwaitRoundSent() { S::Until("the given item's look sent", &HeldSent, &JudgeRoundTaken); }
void GiveRound() { PressGive(&AwaitRoundSent); }
void StageRound() { Stage(g_item, &GiveRound); }

void BeginRounds() {
    uint32_t kerfur = 0;
    if (!S::EidOf(g_omega.Get(), kerfur)) return Invalid("the second kerfur is gone");
    ue_wrap::puppet::DisableMovementTick(g_omega.Get());
    if (!PlaceBeside()) return Invalid("the second kerfur was not put beside the guest");
    Send(Word::kKerfur, kerfur);
    g_item = Item::Box;
    StageRound();
}

void SecondKerfur() {
    void* const body = S::GuestBody();
    void* const omega = body ? S::Spawn(kOmega, 100.f, 0.f, body) : nullptr;
    if (!omega) return Invalid("the second kerfur did not spawn");
    g_omega.Set(omega);
    S::AwaitEid(g_omega, "the second kerfur's element id", &BeginRounds);
}

// ---- the kerfur's end ----

bool Left() {
    const std::vector<void*> born = NewLoose(kDisc, g_before);
    if (born.size() > 1) Fail("the kerfur's end left %zu new discs on the host, not one", born.size());
    return born.size() == 1 && S::EidOf(born[0], g_eid);
}

void JudgeLeft() {
    Tell(Word::kEnded);
    S::AwaitOk(Leg::Ended, &SecondKerfur);
}

void EndKerfur() {
    g_before = Live(kDisc);
    if (!E::DestroyActor(g_omega.Get())) return Invalid("the kerfur was not ended");
    S::Until("the disc the kerfur's end leaves", &Left, &JudgeLeft);
}

void NoteEnd() {
    Tell(Word::kEnding);
    S::AwaitOk(Leg::Noted, &EndKerfur);
}

// ---- the host's own press on a kerfur that serves the guest ----

void HostPress() {
    void* const me = Me();
    if (!me) return Invalid("the host's player is not at the controls");
    if (!HandOf(me) && !HoldNew(me, kDisc)) return Invalid("no disc came into the host's hand");
    if (!Press(me)) return Invalid("the host's take_object did not run");
    if (!Held()) return Fail("the host's press: the kerfur took nothing in that call");
    if (HandOf(me)) return Fail("the host's press: the host's item stayed in its hand");
    if (!ServesGuest()) return Fail("the host's press: the kerfur stopped serving the guest");
    UE_LOGI("[KCOL] held: the host's own press took its item in the call, and the kerfur still serves the guest");
    S::Until("the look of the host's disc sent", &HeldSent, &NoteEnd);
}

// ---- the guest takes back ----

void CheckReturned() {
    void* const me = Me();
    I::EquipRecord now;
    if (!me || !I::ReadHold(now)) return Invalid("the host's hand did not read");
    if (HandOf(me) != g_handPawn || now.propName != g_hand.propName || now.propKey != g_hand.propKey ||
        now.data.className != g_hand.data.className || now.tag != g_hand.tag)
        return Fail("the guest's take back changed the host's hand: %ls then, %ls now", g_hand.data.className.c_str(),
                    now.data.className.c_str());
    if (!ServesGuest()) return Fail("the guest's take back ended the kerfur's service of it");
    Tell(Word::kReturned);
    S::AwaitOk(Leg::Returned, [] {
        if (ObjectAt(g_eid)) return Fail("the guest has the item in its hand and the host's still stands");
        HostPress();
    });
}

void AskBack() {
    void* const me = Me();
    if (!me || !I::ReadHold(g_hand)) return Invalid("the host's hand did not read");
    g_handPawn = HandOf(me);
    PressBack(&CheckReturned);
}

// ---- the guest gives ----

void JudgeTook() {
    void* const held = Held();
    if (!IsMarked(held)) return Fail("the held disc lost the mark of the guest's disc");
    size_t marked = 0;
    for (void* disc : Live(kDisc))
        if (!OnPlayer(disc) && IsMarked(disc)) ++marked;
    if (marked != 1) return Fail("%zu discs with the guest's mark stand, not the kerfur's one", marked);
    if (!ServesGuest()) return Fail("the take ended the kerfur's service of the guest");
    Tell(Word::kTook);
    S::AwaitOk(Leg::Took, &AskBack);
}

void AwaitGiven() { S::Until("the given disc's look sent", &HeldSent, &JudgeTook); }
void GiveMarked() { PressGive(&AwaitGiven); }
void StageMarked() { Stage(Item::MarkedDisc, &GiveMarked); }

void Follow() {
    if (!PlaceBeside()) return Invalid("the kerfur was not put beside the guest");
    Send(Word::kFollow);
    S::Until("the kerfur serving the guest", &ServesGuest, &StageMarked);
}

// ---- the host takes back ----

void JudgeTakenBack() {
    Tell(Word::kTakenBack);
    S::AwaitOk(Leg::TakenBack, &Follow);
}

void TakeBack() {
    void* const me = Me();
    if (!me || !Press(me)) return Invalid("the host's second take_object did not run");
    if (Held()) return Invalid("the host's take back did not take from the kerfur");
    S::Until("the empty hand's look sent", &NothingSent, &JudgeTakenBack);
}

// ---- the rejoin, while the kerfur holds ----

void JudgeJoined() {
    uint32_t kerfur = 0;
    if (!S::EidOf(g_omega.Get(), kerfur)) return Invalid("the kerfur is gone after the rejoin");
    Send(Word::kKerfur, kerfur);
    Tell(Word::kJoined);
    S::AwaitOk(Leg::Rejoined, &TakeBack);
}

void AwaitJoinedSent() { S::Until("the held disc's look sent to the joiner", &HeldSent, &JudgeJoined); }
bool Rejoined() { return S::Back() && S::GuestIn(); }

bool GuestGone() {
    if (Sess()->connected()) return false;
    S::ForgetSent();
    return true;
}

void AwaitReturn() {
    S::Until("the second life and the end of its join", &Rejoined, &AwaitJoinedSent, S::kRejoinBoundMs);
}

void SendAway() {
    Send(Word::kLeave);
    S::Until("the guest's leaving", &GuestGone, &AwaitReturn);
}

// ---- the kerfur moves with what it holds ----

void Move() {
    void* const omega = g_omega.Get();
    FVector at{};
    if (!omega || !E::TryGetActorLocation(omega, at) || !E::SetActorLocation(omega, {at.X, at.Y + kMoveCm, at.Z}) ||
        !E::TryGetActorLocation(omega, at))
        return Invalid("the kerfur was not moved");
    Send(Word::kPlaceX, static_cast<uint32_t>(static_cast<int32_t>(at.X) + static_cast<int32_t>(kPlaceZero)));
    Send(Word::kPlaceY, static_cast<uint32_t>(static_cast<int32_t>(at.Y) + static_cast<int32_t>(kPlaceZero)));
    Tell(Word::kMoved);
    S::AwaitOk(Leg::Moved, &SendAway);
}

// ---- the host takes ----

void JudgeShown() {
    Tell(Word::kShown);
    S::AwaitOk(Leg::Shown, &Move);
}

}  // namespace

void HeldBegin(void* omega) {
    g_omega.Set(omega);
    uint32_t kerfur = 0;
    if (!S::EidOf(omega, kerfur)) return Invalid("the kerfur has no element id");
    ue_wrap::puppet::DisableMovementTick(omega);  // it stands where it is put
    void* const me = Me();
    if (!me || !HoldNew(me, kDisc) || !Press(me)) return Invalid("the host's take of a red disc did not run");
    if (!Held()) return Invalid("the host's kerfur took nothing");
    Send(Word::kKerfur, kerfur);
    S::Until("the held disc's look sent", &HeldSent, &JudgeShown);
}

}  // namespace coop::dev::kerfur_colour_drill::detail
