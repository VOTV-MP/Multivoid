// coop/dev/kerfur_colour_drill_held_guest.cpp -- see coop/dev/kerfur_colour_drill.h: the held arm's guest, which judges
// its copy of the host's kerfur and presses on it as a player does. Each job waits for its own event and is judged
// once; the host bounds every wait (kerfur_colour_drill_held_host).

#include "kerfur_colour_drill_detail.h"  // co-located private header (src tree, not include/)

#include "../creatures/npc_mirror_families.h"  // Look, the held one

#include "coop/creatures/creature_show_copy.h"  // SetLookObserver, Holds
#include "coop/creatures/kerfur_held.h"
#include "coop/dev/container_fixture.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_packs.h"  // kBoxPath, kBoxClass
#include "coop/element/registry.h"
#include "coop/props/hand_give.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_timeline.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace coop::dev::kerfur_colour_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace K  = ue_wrap::kerfur;
namespace R  = ue_wrap::reflection;
namespace I  = ue_wrap::inventory;
namespace ci = ue_wrap::container_inventory;
namespace CF = coop::dev::container_fixture;
namespace PR = coop::prop_act_request;
namespace TL = ue_wrap::engine_timeline;
namespace B  = coop::npc_mirror_brain;
using coop::net::PropActReason;
using ue_wrap::FVector;

constexpr float kHandReachCm = 120.f;  // the held prop from its kerfur
constexpr float kPlaceCm = 30.f;       // the copy from the word's place
constexpr float kSameCm = 15.f;        // the offset, and the grab point from the pivots' middle
constexpr float kBoxAheadCm = 80.f;

enum class Job {
    None, Shown, Moved, Joined, TakenBack, Follow, Stage, Press, Took, Returned, Pocketed, Ending, Ended
};

Job      g_job = Job::None;
uint32_t g_kerfur = 0, g_eid = 0;
Item     g_item = Item::Disc;    // of the stage, or of the pocket
FVector  g_place{}, g_off{};     // where the host's kerfur stands, and the offset at the first judge
uint32_t g_writtenKerfur = 0, g_writtenProp = 0;  // the newest look of what is held written on a copy
uint32_t g_refused = 0;          // refusals before the press
int      g_invBase = 0;          // the items of the round in the inventory before it was taken
bool     g_boxSpawned = false;
ue_wrap::CachedObjRef g_box;
std::vector<void*>    g_before;  // the discs before the kerfur's end

void OnLook(coop::creature_show_copy::LookPoint point, uint32_t eid, void*, const B::Look* look, int32_t value) {
    if (point != coop::creature_show_copy::LookPoint::Written || !look || look->kind != B::Look::Kind::Held) return;
    g_writtenKerfur = eid;
    g_writtenProp = static_cast<uint32_t>(value);
}

void Done(Leg leg) {
    g_job = Job::None;
    Send(Word::kOk, static_cast<uint32_t>(leg));
}

void GiveUp(Why why) {
    g_job = Job::None;
    Send(Word::kInvalid, static_cast<uint32_t>(why));
}

void* Copy() {
    void* const copy = ObjectAt(g_kerfur);
    return copy && !coop::creature_show_copy::Holds(g_kerfur) ? copy : nullptr;
}

uint32_t EidOfActor(void* actor) {
    const coop::element::ElementId id = coop::element::Registry::Get().EidForActor(actor);
    return id == coop::element::kInvalidId ? 0 : static_cast<uint32_t>(id);
}

void* HandOf(void* me) {
    E::MainPlayerGrabState hands{};
    return E::ReadMainPlayerGrabState(me, hands) ? hands.holdingActor : nullptr;
}

uint32_t Refusals() {
    uint32_t sum = 0;
    for (uint8_t r = 1; r < coop::net::kPropActReasons; ++r)
        sum += PR::dev::RefusedCount(static_cast<PropActReason>(r));
    return sum;
}

bool HasMark(const ue_wrap::save_record::SaveRecord& r) {
    for (const auto& group : r.strings)
        if (std::find(group.begin(), group.end(), kMark) != group.end()) return true;
    return false;
}

// The save's hand slot holds a disc, the marked one when `marked`.
bool HandHoldsDisc(bool marked) {
    I::EquipRecord hold;
    return I::ReadHold(hold) && hold.data.className == kDisc && (!marked || HasMark(hold.data));
}

int DiscsIn(const ue_wrap::save_record::SaveRecord& box) {
    int32_t index = -1, length = -1;
    std::vector<ue_wrap::save_record::SaveRecord> records;
    if (!ci::ContainerStackIndex(box, index) || !ci::ReadStack(index, records, 16, length)) return 0;
    return static_cast<int>(std::count_if(records.begin(), records.end(),
                                          [](const auto& r) { return r.className == kDisc; }));
}

// The items of the round in this player's inventory; a box counts with a disc in it.
int InInventory(Item item) {
    I::PlayerInventory inv;
    if (!I::ReadAll(inv)) return 0;
    const wchar_t* const cls = item == Item::Box ? coop::dev::drill_packs::kBoxClass : kFood;
    return static_cast<int>(std::count_if(inv.inventory.begin(), inv.inventory.end(), [&](const auto& r) {
        return r.className == cls && (item != Item::Box || DiscsIn(r) > 0);
    }));
}

// The gem boxes in this player's inventory with no disc in them.
int EmptyBoxes() {
    I::PlayerInventory inv;
    if (!I::ReadAll(inv)) return 0;
    return static_cast<int>(std::count_if(inv.inventory.begin(), inv.inventory.end(), [](const auto& r) {
        return r.className == coop::dev::drill_packs::kBoxClass && DiscsIn(r) == 0;
    }));
}

// The copy has the prop of the word in its hand with the arms up. A copy told of it that neither holds nor waits is a
// FAIL: the look was written and nothing came of it.
bool InHand(void* copy, const char* leg) {
    if (coop::kerfur_held::dev::LastPutEid() != g_eid) {
        if (g_writtenKerfur == g_kerfur && g_writtenProp == g_eid && !coop::kerfur_held::HoldsOrAwaits(copy))
            Fail("%s: the look of prop eid=%u was written on the copy, which holds nothing and waits for nothing", leg,
                 g_eid);
        return false;
    }
    TL::State arms{};
    return TL::Read(ObjectField(copy, L"grabAnim"), arms) && !arms.playing;
}

// The copy's `holdObject` is the mirror of the word's prop, attached to it and near it; `off` is where. Says its FAIL.
bool Holding(void* copy, const char* leg, FVector& off) {
    void* const prop = ObjectAt(g_eid);
    void* parent = nullptr;
    if (!prop || K::HeldObject(copy) != prop) {
        Fail("%s: the copy's holdObject is not the mirror of prop eid=%u (mirror %d)", leg, g_eid, prop ? 1 : 0);
        return false;
    }
    if (!E::GetAttachParentActor(prop, parent) || parent != copy) {
        Fail("%s: prop eid=%u is not attached to the copy", leg, g_eid);
        return false;
    }
    if (!OffsetInKerfur(copy, prop, off)) {
        Invalid("%s: the prop's place from the copy did not read", leg);
        return false;
    }
    if (Apart(off, FVector{}) > kHandReachCm) {
        Fail("%s: prop eid=%u is %.0f cm from the copy", leg, g_eid, static_cast<double>(Apart(off, FVector{})));
        return false;
    }
    return true;
}

void Shown() {
    void* const copy = Copy();
    const char* const leg = LegName(Leg::Shown);
    FVector off{};
    if (!copy || !InHand(copy, leg) || !Holding(copy, leg, off)) return;
    g_off = off;
    Done(Leg::Shown);
}

void Moved() {
    void* const copy = Copy();
    const char* const leg = LegName(Leg::Moved);
    FVector at{};
    if (!copy || !E::TryGetActorLocation(copy, at)) return;
    if (Apart({at.X, at.Y, 0.f}, {g_place.X, g_place.Y, 0.f}) > kPlaceCm) return;
    FVector off{};
    if (!Holding(copy, leg, off)) return;
    if (Apart(off, g_off) > kSameCm)
        return Fail("%s: the prop is %.0f,%.0f,%.0f from the copy, it was %.0f,%.0f,%.0f", leg,
                    static_cast<double>(off.X), static_cast<double>(off.Y), static_cast<double>(off.Z),
                    static_cast<double>(g_off.X), static_cast<double>(g_off.Y), static_cast<double>(g_off.Z));
    void* const anim = ObjectField(copy, L"anim");
    const int32_t grabAt = anim ? R::FindPropertyOffset(R::ClassOf(anim), L"grabLoc") : -1;
    FVector a{}, b{}, grab{};
    if (grabAt < 0 || !E::TryGetComponentLocation(ObjectField(copy, L"grabPivot1"), a) ||
        !E::TryGetComponentLocation(ObjectField(copy, L"grabPivot2"), b))
        return Invalid("%s: the copy's grab points did not read", leg);
    std::memcpy(&grab, static_cast<const uint8_t*>(anim) + grabAt, sizeof(grab));
    const FVector mid{(a.X + b.X) * 0.5f, (a.Y + b.Y) * 0.5f, (a.Z + b.Z) * 0.5f};
    if (Apart(grab, mid) > kSameCm)
        return Fail("%s: the copy's anim grabLoc is %.0f cm from its pivots' middle", leg,
                    static_cast<double>(Apart(grab, mid)));
    Done(Leg::Moved);
}

// After the rejoin: the save's own disc in the copy's hand, if the load made one, is gone.
void Joined() {
    void* const copy = Copy();
    const char* const leg = LegName(Leg::Rejoined);
    FVector off{};
    if (!copy || !InHand(copy, leg) || !Holding(copy, leg, off)) return;
    size_t ofEid = 0, attached = 0;
    for (void* disc : Live(kDisc)) {
        void* parent = nullptr;
        if (EidOfActor(disc) == g_eid) ++ofEid;
        if (E::GetAttachParentActor(disc, parent) && parent == copy) ++attached;
    }
    if (ofEid != 1 || attached != 1)
        return Fail("%s: %zu discs of eid %u stand, %zu discs are attached to the copy", leg, ofEid, g_eid, attached);
    Done(Leg::Rejoined);
}

void TakenBack() {
    void* const copy = ObjectAt(g_kerfur);
    const char* const leg = LegName(Leg::TakenBack);
    TL::State arms{};
    if (!copy || !TL::Read(ObjectField(copy, L"grabAnim"), arms)) return Invalid("%s: the copy did not read", leg);
    if (ObjectAt(g_eid)) return Fail("%s: the mirror of prop eid=%u still stands", leg, g_eid);
    if (K::HeldObject(copy)) return Fail("%s: the copy still holds something", leg);
    if (!arms.reverse) return Fail("%s: the copy's arms were not lowered", leg);
    Done(Leg::TakenBack);
}

void Act(const wchar_t* action) {
    void* const copy = Copy();
    void* const me = Me();
    if (!copy || !me) return;
    g_refused = Refusals();
    if (!K::RunActionName(copy, me, action)) return GiveUp(Why::NoDispatch);
    g_job = Job::None;
}

// A gem box of the guest's own with a disc in it, taken by the game's pickup once its contents slot is bound.
void StageBox(void* me) {
    if (!g_boxSpawned) {
        FVector at{};
        g_invBase = InInventory(Item::Box);
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr) || !E::TryGetActorLocation(me, at))
            return GiveUp(Why::NoHand);
        const FVector f = E::GetActorForwardVector(me);
        void* box = nullptr;
        if (CF::Spawn(coop::dev::drill_packs::kBoxPath,
                      {at.X + f.X * kBoxAheadCm, at.Y + f.Y * kBoxAheadCm, at.Z}, box) != CF::Spawned::Ok)
            return GiveUp(Why::NoHand);
        g_box.Set(box);
        g_boxSpawned = true;
        return;
    }
    void* const box = g_box.Get();
    if (!box) return GiveUp(Why::NoHand);
    if (!CF::SlotBound(box)) return;
    bool collected = false;
    I::EquipRecord hold;
    if (CF::Fill(box, R::FindClass(kDisc), 1) != 1 || !E::CallMainPlayerHoldObject(me, box, collected) || !collected ||
        !I::ReadHold(hold) || hold.data.className != coop::dev::drill_packs::kBoxClass || DiscsIn(hold.data) != 1)
        return GiveUp(Why::NoHand);
    Done(Leg::Staged);
}

void Stage() {
    void* const me = Me();
    if (!me) return;
    if (g_item == Item::Box) return StageBox(me);
    if (g_item == Item::Food) {
        g_invBase = InInventory(Item::Food);
        I::EquipRecord hold;
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr) || !HoldNew(me, kFood) || !I::ReadHold(hold) ||
            hold.data.className != kFood)
            return GiveUp(Why::NoHand);
        return Done(Leg::Staged);
    }
    if (!HoldNew(me, kDisc, g_item == Item::MarkedDisc)) return GiveUp(Why::NoHand);
    Done(Leg::Staged);
}

void Took() {
    void* const copy = Copy();
    void* const me = Me();
    const char* const leg = LegName(Leg::Took);
    FVector off{};
    if (!copy || !me || !InHand(copy, leg) || !Holding(copy, leg, off)) return;
    if (HandOf(me)) return Fail("%s: the guest's hand is not empty", leg);
    Done(Leg::Took);
}

// The host's give has come with the word; the hold it asks for is answered by the hand or by a refusal.
void Returned() {
    void* const me = Me();
    const char* const leg = LegName(Leg::Returned);
    const uint32_t given = coop::hand_give::dev::LastGiveEid();
    if (given != g_eid) return Fail("%s: the host's give named eid %u, the kerfur dropped eid %u", leg, given, g_eid);
    if (Refusals() > g_refused) return Fail("%s: the host refused the hold", leg);
    if (!me || !HandOf(me)) return;
    if (!HandHoldsDisc(true)) return Fail("%s: the hand holds no marked disc", leg);
    Done(Leg::Returned);
}

// The hand held a disc: what the kerfur gives back goes into the inventory.
void Pocketed() {
    const char* const leg = LegName(Leg::Pocketed);
    const uint32_t given = coop::hand_give::dev::LastGiveEid();
    if (given != g_eid) return Fail("%s: the host's give named eid %u, the kerfur dropped eid %u", leg, given, g_eid);
    if (Refusals() > g_refused) return Fail("%s: the host refused the pocket", leg);
    if (InInventory(g_item) <= g_invBase) {
        if (g_item == Item::Box && EmptyBoxes() > 0)
            return Fail("%s: the box went into the inventory without its disc", leg);
        return;
    }
    if (!HandHoldsDisc(false)) return Fail("%s: the other item left the hand", leg);
    Done(Leg::Pocketed);
}

void Ending() {
    if (!ObjectAt(g_eid)) return;
    g_before = Live(kDisc);
    Done(Leg::Noted);
}

void JudgeLeft() {
    void* const disc = ObjectAt(g_eid);
    if (!disc) return;
    const std::vector<void*> born = NewLoose(kDisc, g_before);
    if (born.size() != 1 || born[0] != disc)
        return Fail("%s: %zu new discs on the guest, and prop eid=%u %s among them", LegName(Leg::Ended), born.size(),
                    g_eid, std::find(born.begin(), born.end(), disc) != born.end() ? "is" : "is not");
    Done(Leg::Ended);
}

float PlaceOf(uint32_t value) {
    return static_cast<float>(static_cast<int32_t>(value) - static_cast<int32_t>(kPlaceZero));
}

}  // namespace

void HeldGuestReady() { coop::creature_show_copy::SetLookObserver(&OnLook); }

bool HeldWord(Word w, uint32_t value) {
    switch (w) {
    case Word::kEid:       g_eid = value; return false;  // the colour arm's too
    case Word::kKerfur:    g_kerfur = value; return true;
    case Word::kPlaceX:    g_place.X = PlaceOf(value); return true;
    case Word::kPlaceY:    g_place.Y = PlaceOf(value); return true;
    case Word::kShown:     g_job = Job::Shown; return true;
    case Word::kMoved:     g_job = Job::Moved; return true;
    case Word::kJoined:    g_job = Job::Joined; return true;
    case Word::kTakenBack: g_job = Job::TakenBack; return true;
    case Word::kFollow:    g_job = Job::Follow; return true;
    case Word::kStage:     g_job = Job::Stage; g_item = static_cast<Item>(value); g_boxSpawned = false; return true;
    case Word::kPress:     g_job = Job::Press; return true;
    case Word::kTook:      g_job = Job::Took; return true;
    case Word::kReturned:  g_job = Job::Returned; return true;
    case Word::kPocketed:  g_job = Job::Pocketed; g_item = static_cast<Item>(value); return true;
    case Word::kEnding:    g_job = Job::Ending; return true;
    case Word::kEnded:     g_job = Job::Ended; return true;
    default:               return false;
    }
}

void HeldGuestTick() {
    switch (g_job) {
    case Job::Shown:     Shown(); break;
    case Job::Moved:     Moved(); break;
    case Job::Joined:    Joined(); break;
    case Job::TakenBack: TakenBack(); break;
    case Job::Follow:    Act(L"follow"); break;
    case Job::Stage:     Stage(); break;
    case Job::Press:     Act(L"take_object"); break;
    case Job::Took:      Took(); break;
    case Job::Returned:  Returned(); break;
    case Job::Pocketed:  Pocketed(); break;
    case Job::Ending:    Ending(); break;
    case Job::Ended:     JudgeLeft(); break;
    case Job::None:      break;
    }
}

void ResetHeldGuest() {
    g_job = Job::None;
    g_kerfur = g_eid = g_writtenKerfur = g_writtenProp = g_refused = 0;
    g_invBase = 0;
    g_boxSpawned = false;
    g_box.Reset();
    g_before.clear();
}

}  // namespace coop::dev::kerfur_colour_drill::detail
