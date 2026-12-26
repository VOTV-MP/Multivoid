// coop/dev/erie_drill_acts.cpp -- the Erie drill's arms that judge a guest's acts on the host's Erie: feed, feed-again,
// feed-wrong-hash, feed-full, feed-kept, feed-kept-full, hit, cut, cut-bare, pickup and collect. See coop/dev/erie_drill.h.
//
// The host lays an Erie hold (collect: an Erie's drag) and names what stands to the client. The client walks to its mirror
// by the director (pickup and collect are refused where the guest stands, so they walk nowhere) and calls the mirror's own
// verb, the call a player's act makes; hit and cut first turn its view until its trace is on the copy. A press that sends
// nothing to the host is judged at the call. Else the client waits for the host's answer, checks what its own hand holds
// and tells the host, which judges by the family's own counters: an arm passes on the refusal it names and on no other.
// feed-kept and feed-kept-full are judged by the client alone: the host's Erie is set to eat nothing, and the food must
// have left the hand at the press and be back once the answer is in. hit is the hit lane's: the host judges at the one
// intent it serves.

#include "erie_drill_detail.h"

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/hit_intent.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_erie.h"
#include "coop/props/prop_act_host.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"   // ReadComponentVisible
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <memory>
#include <string>

namespace coop::dev::erie_drill::detail {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace PE = coop::prop_act_erie;
namespace PH = coop::prop_act_host;

namespace {

constexpr float kWalkReachCm = 150.f;
constexpr float kActDistCm = 250.f;   // a press from no farther than this is well inside the family's reach
constexpr int kWalkDeadlineS = 120;
constexpr int kWalks = 5;             // the Erie wanders: walked after again when it has moved off
constexpr uint8_t kActionPickUp = 7;
constexpr const wchar_t* kCheeseClass = L"prop_food_cheese_C";
constexpr const wchar_t* kCheeseKey = L"erieDrillCheese1";     // the guest's cheese and crowbar are told apart by key
constexpr const wchar_t* kCrowbarClass = L"prop_crowbar_C";
constexpr const wchar_t* kCrowbarKey = L"erieDrillCrowbar1";

// The arms whose host's Erie is set to eat nothing, so that the answer is "not eaten".
bool Keeps() { return CurrentArm() == Arm::FeedKept || CurrentArm() == Arm::FeedKeptFull; }
bool Feeds() {
    const Arm a = CurrentArm();
    return a == Arm::Feed || a == Arm::FeedAgain || a == Arm::FeedWrongHash || a == Arm::FeedFull || Keeps();
}
bool Twice() { return CurrentArm() == Arm::FeedAgain || CurrentArm() == Arm::FeedFull; }
bool Carries() { return CurrentArm() == Arm::Pickup || CurrentArm() == Arm::Collect; }
PE::Op OpOf() { return Feeds() ? PE::Op::Feed : PE::Op::Cut; }
int OpIndex() { return static_cast<int>(OpOf()); }

coop::element::ElementType Laid() { return CurrentArm() == Arm::Collect ? kDragType : kErieType; }

float DistanceTo(void* me, void* copy) {
    ue_wrap::FVector a{}, b{};
    if (!E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(copy, b)) return 1.e9f;
    return std::hypot(a.X - b.X, a.Y - b.Y, a.Z - b.Z);
}

// ---- the host's half ----

enum class HS { Start, WaitNamed, WaitReady, WaitActed, WaitIdle, WaitAgain, WaitVerdict };
HS g_h = HS::Start;
Wait g_hostWait;
uint32_t g_hostEid = 0;
uint32_t g_handBase = 0, g_ruleBase = 0;   // the lane's own tallies at the naming

// The hit arm: what the host saw as it served the guest's intents for its Erie.
struct Hit {
    uint32_t served = 0;          // intents served for the named Erie
    bool applied = false;         // the newest one ran the Erie's addDamage
    const char* refusal = nullptr;
    bool stands = false;          // the Erie, as the intent was served
};
Hit g_hit;

void OnServed(uint32_t eid, bool served, const char* reason) {
    if (eid != g_hostEid) return;
    ++g_hit.served;
    g_hit.applied = served;
    g_hit.refusal = reason;
    g_hit.stands = MirrorOf(g_hostEid, kErieType) != nullptr;
}

void JudgeHit() {
    if (!g_hit.applied)
        return Fail("the host refused the guest's hit: %s", g_hit.refusal ? g_hit.refusal : "no reason given");
    if (g_hit.served != 1 || g_hit.stands)
        return Fail("the guest's hit did not end the host's Erie once (%u served, the Erie %s)", g_hit.served,
                    g_hit.stands ? "stands" : "ended");
    // The object index hears of a birth a tick or more later, and by then the drag may be the living Erie it turns into.
    const int left = CountDrags().all + CountLiving().all;
    if (!left) {
        g_hostWait.Late("nothing the ended Erie left behind was ever indexed", kBoundMs * 3);
        return;
    }
    if (left > 1) return Fail("one hit left %d of the Erie's kind in the host's world", left);
    coop::hit_intent::dev::SetServedObserver(nullptr);
    Pass("the guest's swing reached the host as one hit: its Erie ended and left its drag");
}

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

std::string HostCounts() {
    const PE::dev::Counts& c = PE::dev::Read();
    const int op = OpIndex();
    return "judged=" + std::to_string(c.judged[op]) + " ran=" + std::to_string(c.ran[op]) +
           " spends=" + std::to_string(c.spends) + " refused: hand=" + std::to_string(c.refusedHand) +
           " hash=" + std::to_string(c.refusedHash) + " spent=" + std::to_string(c.refusedSpent) +
           " untaken=" + std::to_string(c.untaken) + " carried=" + std::to_string(c.refusedCarried);
}

// The client's first act is made and its answer is in.
void JudgeFirst() {
    const PE::dev::Counts& c = PE::dev::Read();
    const int op = OpIndex();
    const bool stands = MirrorOf(g_hostEid, Laid()) != nullptr;
    const std::string counts = HostCounts();
    switch (CurrentArm()) {
    case Arm::Feed:
        if (c.ran[op] == 1 && c.spends == 1 && stands) return Pass("the host's Erie ate the guest's item, one use spent");
        return Fail("the guest's feed was not eaten and spent once on the host (%s)", counts.c_str());
    case Arm::FeedAgain:
        if (c.ran[op] != 1 || c.spends != 1)
            return Fail("the first feed was not eaten and spent once on the host (%s)", counts.c_str());
        return HostGo(HS::WaitIdle);
    case Arm::FeedWrongHash:
        if (c.ran[op] > 0) return Fail("the host's Erie ate on the hash of another item (%s)", counts.c_str());
        if (c.refusedHash == 1 && PH::TallyOf(PH::Tally::FitFamilyHand) == g_handBase + 1 && stands &&
            coop::hand_spend::Left(kSlot, 1) == 1 && coop::hand_item::HeldClass(kSlot) == L"prop_food_cheese_C")
            return Pass("the feed naming another item was refused by its hash; the guest's item and its use stand");
        return Fail("the feed naming another item was not refused by its hash alone (%s)", counts.c_str());
    case Arm::FeedFull:
        if (c.judged[op] == 0 && c.spends == 0 && coop::hand_spend::Left(kSlot, 1) == 1) return HostGo(HS::WaitIdle);
        return Fail("a press on an eating Erie reached the host (%s)", counts.c_str());
    case Arm::Cut:
        if (c.ran[op] == 1 && !stands) return Pass("the guest's cut ran on the host's Erie, and it ended");
        return Fail("the guest's cut did not end the host's Erie (%s, the Erie %s)", counts.c_str(),
                    stands ? "stands" : "ended");
    case Arm::CutBare:
        if (c.ran[op] > 0) return Fail("the host cut its Erie for an empty hand (%s)", counts.c_str());
        if (c.refusedHand == 1 && PH::TallyOf(PH::Tally::FitFamilyHand) == g_handBase + 1 && stands)
            return Pass("the cut with no knife was refused by the hand, and the Erie stands");
        return Fail("the cut with no knife was not refused by the hand alone (%s)", counts.c_str());
    case Arm::Pickup:
        if (stands && CountDrags().all == 0) return Pass("the guest's pick-up was cancelled, and the Erie stands on both");
        return Fail("the host's Erie %s and %d drag(s) stand after the guest's pick-up", stands ? "stands" : "ended",
                    CountDrags().all);
    case Arm::Collect:
        if (stands) return Pass("the guest's collect was cancelled, and the drag stands on both");
        // A drag that turned itself into a live Erie ended by its own tick, not by the guest's collect.
        if (CountLiving().all > 0) return Invalid("the host's drag turned into a live Erie: the collect was not judged");
        return Fail("the host's drag ended on the guest's collect");
    default:
        return;
    }
}

// The second press's answer is in (feed-again, feed-full).
void JudgeSecond() {
    const PE::dev::Counts& c = PE::dev::Read();
    const int op = OpIndex();
    const std::string counts = HostCounts();
    if (CurrentArm() == Arm::FeedAgain) {
        if (c.ran[op] > 1) return Fail("the host's Erie ate twice on one hold (%s)", counts.c_str());
        if (c.ran[op] == 1 && c.refusedSpent == 1 && PH::TallyOf(PH::Tally::FitFamilyRule) == g_ruleBase + 1)
            return Pass("the second feed of one hold was refused by its spend");
        return Fail("the second feed of one hold was not refused by its spend (%s)", counts.c_str());
    }
    if (c.ran[op] == 1 && c.spends == 1) return Pass("the item not asked for while the Erie ate was eaten once it was done");
    Fail("the item the guest kept while the Erie ate was not eaten afterwards (%s)", counts.c_str());
}

// ---- the client's half ----

enum class CSt { WaitReady, WaitWord, WaitMirror, Walk, Hand, Aim, WaitGo, Press, WaitReply, WaitOwed, WaitAgain, WaitDone,
                 Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_eid = 0;
int g_walks = 0;
bool g_second = false;           // the second press (feed-again, feed-full)
uint32_t g_repliesBase = 0;
ue_wrap::CachedObjRef g_item;    // the item the client took into its hand
coop::director::AimFan g_fan;    // hit, cut: the guest's view turned until its trace is on the copy

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

void StartWalk(void* copy) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(copy, at)) return Invalid("the mirror's place did not read");
    if (++g_walks > kWalks) return Invalid("the Erie moved off after every walk to it");
    g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS, false, copy);
    if (!g_walk) return Invalid("the walk to the Erie did not start");
    Fact("walking to the mirrored Erie by the director");
    ClientGo(CSt::Walk);
}

// Whether the hand holds the item of that class and key: the one taken, or the one a give-back wrote.
bool InHand(const wchar_t* cls, const wchar_t* key) {
    void* const held = coop::hand_carry::LocalHeld();
    return held && R::ClassNameOf(held) == cls && ue_wrap::prop::GetKeyString(held) == key;
}

// Whether the copy holds its food up: the look the host's meal puts on it.
bool HoldsFoodUp(void* copy) {
    void* const meal = ObjectOf(copy, L"cheesecube");
    bool visible = false;
    return meal && E::ReadComponentVisible(meal, visible) && visible;
}

// What the arm's act needs in the hand.
void TakeItem() {
    if (Feeds()) {
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"cheese", kCheeseClass, nullptr, kCheeseKey))
            return Invalid("a cheese did not come into the guest's hand");
    } else if (CurrentArm() == Arm::Hit) {
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"crowbar", kCrowbarClass))
            return Invalid("a crowbar did not come into the guest's hand");
    } else if (CurrentArm() == Arm::Cut) {
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"knife", L"prop_knife_C"))
            return Invalid("a knife did not come into the guest's hand");
    } else if (CurrentArm() == Arm::CutBare) {
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr)) return Invalid("the guest's hand did not empty");
    }
    ClientGo(CSt::Hand);
}

// The mirror's own verb, with the parameters its body or the family's watch reads.
enum class Verb : uint8_t { UsedOn, Damage, Slice, Action, Collect };
bool CallVerb(void* copy, Verb verb, void* me, void* held) {
    static const wchar_t* const kNames[] = {L"playerUsedOn", L"addDamage", L"slice", L"actionOptionIndex",
                                            L"playerTryToCollect"};
    ue_wrap::ParamFrame pf(
        R::FindDispatchFunctionCached(R::ClassOf(copy), kNames[static_cast<int>(verb)]));
    if (!pf.valid()) return false;
    switch (verb) {
    case Verb::UsedOn:
        pf.Set<void*>(L"player", me);
        pf.Set<void*>(L"holdObject", held);
        break;
    case Verb::Damage:
        pf.Set<void*>(L"actor", me);
        pf.Set<float>(L"damage", 10.f);
        break;
    case Verb::Action:
        pf.Set<void*>(L"player", me);
        pf.Set<uint8_t>(L"action", kActionPickUp);
        break;
    case Verb::Collect:
        pf.Set<void*>(L"player", me);
        break;
    case Verb::Slice: break;
    }
    return ue_wrap::Call(copy, pf);
}

// The pick-up and the collect: refused on this machine, judged here at the call, then by the host on its own actor.
void PressCarry(coop::net::Session& s, void* copy, void* me) {
    const bool drag = CurrentArm() == Arm::Collect;
    const uint32_t refused = PE::dev::Read().refusedCarry;
    if (!CallVerb(copy, drag ? Verb::Collect : Verb::Action, me, nullptr))
        return Invalid("the pick-up on the mirror did not dispatch");
    if (MirrorOf(g_eid, Laid()) != copy)
        return Fail("this client's own %s ran on its mirror: the copy ended here", drag ? "collect" : "pick-up");
    if (coop::hand_carry::LocalHeld()) return Fail("this client holds an item made from its mirror");
    if (PE::dev::Read().refusedCarry != refused + 1) return Fail("the pick-up of the mirror was not refused");
    Say(s, kActed);
    Fact("the pick-up was refused here and the mirror stands; told the host");
    g_c = CSt::Done;
}

// The swing: the copy's addDamage as a player's hit calls it. The hit lane claims it and sends one intent.
void PressHit(coop::net::Session& s, void* copy, void* me) {
    const uint32_t before = coop::hit_intent::dev::SentCount();
    if (!CallVerb(copy, Verb::Damage, me, nullptr)) return Invalid("the swing's addDamage on the mirror did not dispatch");
    const uint32_t sent = coop::hit_intent::dev::SentCount() - before;
    if (sent != 1) return Fail("the guest's swing at the mirrored Erie sent %u hit intent(s), not one", sent);
    Say(s, kActed);
    Fact("the swing at the mirrored Erie sent one hit intent; told the host");
    g_c = CSt::Done;
}

// The cut as one press of the fire key makes it: the knife's slice, then the swing's addDamage, the trace on the copy.
void PressCut(void* copy, void* me) {
    const int op = OpIndex();
    const uint32_t asked = PE::dev::Read().asked[op];
    const uint32_t sent = coop::hit_intent::dev::SentCount();
    g_repliesBase = PE::dev::Read().replies[op];
    if (!CallVerb(copy, Verb::Slice, me, nullptr) || !CallVerb(copy, Verb::Damage, me, nullptr))
        return Invalid("the cutting press on the mirror did not dispatch");
    if (PE::dev::Read().asked[op] == asked) return Fail("the cut of the mirrored Erie asked nothing of the host");
    if (coop::hit_intent::dev::SentCount() != sent) return Fail("the swing of the cutting press was sent as a hit too");
    Fact("the cut of the mirrored Erie is asked of the host, and no hit was sent");
    ClientGo(CSt::WaitReply);
}

// feed-full's first press meets an Erie whose copy holds its food up: nothing is asked, and the item stays.
void PressEating(coop::net::Session& s, void* copy, void* me) {
    const uint32_t asked = PE::dev::Read().asked[OpIndex()];
    if (!CallVerb(copy, Verb::UsedOn, me, coop::hand_carry::LocalHeld()))
        return Invalid("the act on the mirror did not dispatch");
    if (PE::dev::Read().asked[OpIndex()] != asked)
        return Fail("the guest asked the host to feed an Erie its own copy shows eating");
    if (!InHand(kCheeseClass, kCheeseKey)) return Fail("the press on an eating Erie took the guest's item");
    Say(s, kActed);
    Fact("the press on the eating Erie asked nothing and the item stays; told the host");
    ClientGo(CSt::WaitAgain);
}

// feed-kept: the item leaves the hand at the press. feed-kept-full takes another one in the same tick.
void PressKept(void* copy, void* me) {
    const int op = OpIndex();
    const uint32_t asked = PE::dev::Read().asked[op];
    g_repliesBase = PE::dev::Read().replies[op];
    if (!CallVerb(copy, Verb::UsedOn, me, coop::hand_carry::LocalHeld()))
        return Invalid("the act on the mirror did not dispatch");
    if (PE::dev::Read().asked[op] == asked) return Fail("the act on the mirrored Erie asked nothing of the host");
    if (coop::hand_carry::LocalHeld()) return Fail("the food stayed in the hand while the host was asked");
    if (CurrentArm() == Arm::FeedKeptFull &&
        !coop::dev::drill_hand::TakeIntoHandNow(L"crowbar", kCrowbarClass, nullptr, kCrowbarKey))
        return Invalid("the other item did not come into the guest's hand");
    Fact("the feed is asked of the host and the food has left the hand");
    ClientGo(CSt::WaitReply);
}

// The answer is in, and with it the give-back: the answer the host's switch makes is a grant of nothing eaten.
void JudgeKept() {
    const PE::dev::Counts& c = PE::dev::Read();
    if (!c.lastGranted) return Invalid("the host refused the feed: an answer of nothing eaten was not judged");
    if (c.lastEaten) return Invalid("the host's Erie ate the cheese: the host's switch did not hold");
    if (CurrentArm() == Arm::FeedKept) {
        if (!InHand(kCheeseClass, kCheeseKey)) return Fail("the food did not come back to the guest's hand");
        return Pass("the food the Erie did not eat came back to the guest's hand");
    }
    if (!InHand(kCrowbarClass, kCrowbarKey))
        return Fail("the item taken meanwhile is not in the guest's hand after the answer");
    if (!coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr)) return Invalid("the guest's hand did not empty");
    Fact("the item taken meanwhile stayed in the hand, and the hand is emptied now");
    ClientGo(CSt::WaitOwed);
}

void Press(coop::net::Session& s, void* copy, void* me) {
    if (Carries()) return PressCarry(s, copy, me);
    if (CurrentArm() == Arm::Hit) return PressHit(s, copy, me);
    if (CurrentArm() == Arm::Cut) return PressCut(copy, me);
    if (Keeps()) return PressKept(copy, me);
    if (CurrentArm() == Arm::FeedFull && !g_second) return PressEating(s, copy, me);
    void* const held = coop::hand_carry::LocalHeld();
    const PE::dev::Counts& c = PE::dev::Read();
    const int op = OpIndex();
    const uint32_t asked = c.asked[op];
    g_repliesBase = c.replies[op];
    if (CurrentArm() == Arm::FeedWrongHash) {
        if (!PE::dev::ForgeFeed(copy, L"prop_food_C", L"cake")) return Invalid("the forged feed was not sent");
    } else {
        const Verb verb = Feeds() ? Verb::UsedOn : Verb::Slice;
        if (!CallVerb(copy, verb, me, held)) return Invalid("the act on the mirror did not dispatch");
    }
    if (PE::dev::Read().asked[op] == asked) return Fail("the act on the mirrored Erie asked nothing of the host");
    Fact("the act on the mirrored Erie is asked of the host");
    ClientGo(CSt::WaitReply);
}

// The host's answer is in: what this client's own hand holds is checked, then the host is told.
void Answered(coop::net::Session& s) {
    const PE::dev::Counts& c = PE::dev::Read();
    void* const me = coop::players::Registry::Get().Local();
    if (Keeps()) return JudgeKept();
    // An eaten feed ends the item once; feed-again keeps it in the hand for its second ask. Under feed-wrong-hash an eating
    // is the host's to judge. A feed the Erie did not eat leaves the guest its item, the one kept or one written back.
    if (Feeds() && CurrentArm() != Arm::FeedWrongHash && c.lastEaten) {
        if (CurrentArm() == Arm::FeedAgain) {
            if (!g_item.Alive()) return Fail("the item the drill held back ended");
        } else if (c.consumed != 1 || g_item.Alive()) {
            return Fail("the eaten feed did not end the guest's item once (%u ended)", c.consumed);
        }
    }
    if (Feeds() && !c.lastEaten && !InHand(kCheeseClass, kCheeseKey))
        return Fail("a feed the Erie did not eat left the guest without its item");
    // The host judges the guest's hand on the word below: a written-back item is announced ahead of it, on the one lane.
    if (void* const held = Feeds() ? coop::hand_carry::LocalHeld() : nullptr) coop::hand_item::AnnounceHeldNow(s, me, held);
    Say(s, g_second ? kActedAgain : kActed);
    Fact("the host answered %s; told the host", c.lastEaten ? "eaten" : c.lastGranted ? "run, nothing eaten" : "refused");
    if (Twice() && !g_second) return ClientGo(CSt::WaitAgain);
    g_c = CSt::Done;
}

}  // namespace

void ActsHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!HostMayStart(s)) return;
        if (CountLiving().all > 0 || CountDrags().all > 0) return Invalid("the host's world already holds an Erie");
        if (Keeps()) PE::dev::HostEatsNothing(true);
        if (CurrentArm() == Arm::Collect) {
            if (!LayDrag()) return Invalid("the Erie drag could not be laid");
        } else if (!LayProp(L"prop_erieHold_C")) {
            return Invalid("the Erie hold did not spawn");
        }
        HostGo(HS::WaitNamed);
        return;
    case HS::WaitNamed: {
        const Counted n = CurrentArm() == Arm::Collect ? CountDrags() : CountLiving();
        if (!n.eid) {
            g_hostWait.Late("nothing with an element id stood where it was laid");
            return;
        }
        g_hostEid = n.eid;
        if (CurrentArm() == Arm::Hit) coop::hit_intent::dev::SetServedObserver(&OnServed);
        g_handBase = PH::TallyOf(PH::Tally::FitFamilyHand);
        g_ruleBase = PH::TallyOf(PH::Tally::FitFamilyRule);
        Say(s, kData | g_hostEid);
        Fact("named eid %u to the client", g_hostEid);
        HostGo(CurrentArm() == Arm::FeedFull ? HS::WaitReady : Keeps() ? HS::WaitVerdict : HS::WaitActed);
        return;
    }
    case HS::WaitReady: {
        if (!Heard(kReady)) {
            g_hostWait.Late("the client never stood ready with its item", kBoundMs * 3);
            return;
        }
        void* const erie = MirrorOf(g_hostEid, kErieType);
        if (!erie) return Invalid("the host's Erie is gone before the drill fed it");
        bool eaten = false;
        if (const char* const why = HostFeeds(erie, eaten)) return Invalid("%s", why);
        if (!eaten || !Eating(erie)) return Invalid("the host's Erie is not eating after the host's feed");
        Say(s, kGo);
        Fact("the host's Erie eats; told the client to feed it");
        HostGo(HS::WaitActed);
        return;
    }
    case HS::WaitActed:
        // The hit is judged by the intent the host served, whenever the client's word comes.
        if (CurrentArm() == Arm::Hit && g_hit.served) return JudgeHit();
        if (CurrentArm() == Arm::Hit || !Heard(kActed)) {
            g_hostWait.Late(CurrentArm() == Arm::Hit ? "no intent of the guest's hit was served" : "the client never made its act",
                            kBoundMs * 3);
            return;
        }
        return JudgeFirst();
    case HS::WaitIdle: {
        void* const erie = MirrorOf(g_hostEid, kErieType);
        if (!erie) return Invalid("the host's Erie is gone before the second feed");
        if (Eating(erie)) {
            g_hostWait.Late("the host's Erie never finished eating");
            return;
        }
        Say(s, kAgain);
        Fact("the host's Erie is done eating; told the client to feed it again");
        HostGo(HS::WaitAgain);
        return;
    }
    case HS::WaitAgain:
        if (!Heard(kActedAgain)) {
            g_hostWait.Late("the client never made its second act", kBoundMs * 3);
            return;
        }
        return JudgeSecond();
    case HS::WaitVerdict:   // feed-kept, feed-kept-full: the client judges
        g_hostWait.Late("the client never said its verdict", kBoundMs * 3);
        return;
    }
}

void ActsClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        Fact("in the host's world");
        ClientGo(CSt::WaitWord);
        return;
    case CSt::WaitWord:
        g_eid = NamedEid();
        if (!g_eid) {
            g_clientWait.Late("the host never named its Erie", kBoundMs * 2);
            return;
        }
        ClientGo(CSt::WaitMirror);
        return;
    case CSt::WaitMirror: {
        void* const copy = MirrorOf(g_eid, Laid());
        if (!copy) {
            g_clientWait.Late("the host's Erie never stood here as a mirror");
            return;
        }
        if (CurrentArm() == Arm::FeedAgain) PE::dev::HoldConsume(true);
        if (Carries()) return ClientGo(CSt::Press);
        return StartWalk(copy);
    }
    case CSt::Walk: {
        if (g_walk && g_walk->state.load() == 0) {
            g_clientWait.Late("the walk to the Erie never ended", static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000);
            return;
        }
        if (!g_walk || g_walk->state.load() != 1) return Invalid("the walk to the Erie did not arrive");
        void* const copy = MirrorOf(g_eid, Laid());
        if (!copy) return Invalid("the mirrored Erie left this client's world during the walk");
        if (DistanceTo(me, copy) > kActDistCm) return StartWalk(copy);
        g_walks = 0;
        if (g_second) return ClientGo(CSt::Press);
        return TakeItem();
    }
    case CSt::Hand: {
        void* const held = coop::hand_carry::LocalHeld();
        if ((Feeds() || CurrentArm() == Arm::Cut || CurrentArm() == Arm::Hit) && !held) {
            g_clientWait.Late("the item never stood in the guest's hand");
            return;
        }
        if (CurrentArm() == Arm::CutBare && held) {
            g_clientWait.Late("the guest's hand never emptied");
            return;
        }
        g_item.Set(held);
        if (CurrentArm() == Arm::Hit || CurrentArm() == Arm::Cut) return ClientGo(CSt::Aim);
        if (CurrentArm() != Arm::FeedFull) return ClientGo(CSt::Press);
        Say(s, kReady);
        return ClientGo(CSt::WaitGo);
    }
    case CSt::Aim: {
        void* const copy = MirrorOf(g_eid, kErieType);
        ue_wrap::FVector at{};
        if (!copy || !E::TryGetActorLocation(copy, at))
            return Invalid("the mirrored Erie left this client's world before the act");
        const auto aim = g_fan.Tick(me, at, E::ReadMainPlayerHitActor(me) == copy);
        if (aim == coop::director::AimFan::State::Failed)
            return Invalid("no view put the guest's trace on the mirrored Erie");
        if (aim != coop::director::AimFan::State::Aimed) return;
        return Press(s, copy, me);   // in the same tick: the trace is on it now
    }
    case CSt::WaitGo: {
        void* const copy = MirrorOf(g_eid, Laid());
        if (!Heard(kGo) || !copy || !HoldsFoodUp(copy)) {
            g_clientWait.Late(Heard(kGo) ? "the copy never held up the food its Erie eats" : "the host never fed its Erie");
            return;
        }
        ClientGo(CSt::Press);
    }
        [[fallthrough]];   // in the same tick: the copy holds its food up now
    case CSt::Press: {
        void* const copy = MirrorOf(g_eid, Laid());
        if (!copy) return Invalid("the mirrored Erie left this client's world before the act");
        if (Feeds() && (!g_item.Alive() || coop::hand_carry::LocalHeld() != g_item.Get()))
            return Invalid("the guest's hand no longer holds the item it took");
        return Press(s, copy, me);
    }
    case CSt::WaitReply:
        if (PE::dev::Read().replies[OpIndex()] == g_repliesBase) {
            g_clientWait.Late("the host never answered the ask");
            return;
        }
        return Answered(s);
    case CSt::WaitOwed:   // feed-kept-full: the lane pays by its own tick
        if (InHand(kCheeseClass, kCheeseKey))
            return Pass("the item taken meanwhile stayed in the hand, and the uneaten food came back once it was empty");
        if (!PE::dev::Owed()) return Fail("nothing is owed any more and the uneaten food is not in the guest's hand");
        g_clientWait.Late("the owed food was never paid into the empty hand");
        return;
    case CSt::WaitAgain:
        if (!Heard(kAgain)) {
            g_clientWait.Late("the host never said to feed again");
            return;
        }
        ClientGo(CSt::WaitDone);
        [[fallthrough]];
    case CSt::WaitDone: {
        void* const copy = MirrorOf(g_eid, kErieType);
        if (!copy) return Invalid("the mirrored Erie left this client's world before the second act");
        if (HoldsFoodUp(copy)) {   // a press now would ask nothing
            g_clientWait.Late("the copy still held food up after the host's Erie was done");
            return;
        }
        g_second = true;
        if (DistanceTo(me, copy) > kActDistCm) return StartWalk(copy);
        return ClientGo(CSt::Press);
    }
    case CSt::Done:
        return;
    }
}

void ActsOnDisconnect() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    coop::hit_intent::dev::SetServedObserver(nullptr);
}

}  // namespace coop::dev::erie_drill::detail
