// coop/props/prop_act_erie.cpp -- see coop/props/prop_act_erie.h.
//
// 0.9.0n eriePlushLive_C (its evil and good forms override none of these). playerUsedOn returns while the Erie eats
// (state 2); else it takes the player's holding_actor when that is a food prop, sets state 2, destroys the actor and plays
// the eat montage, after which the Erie turns to player 0. addDamage runs bonked whatever its arguments: an erieDrag_C is
// born and the Erie ends. slice mints an erieChop_C below the Erie and ends it. actionOptionIndex 7 mints the drag, has
// the player pick it up and ends the Erie.
// erieDrag_C.playerTryToCollect (its two forms too) mints a plushHold in the player's hand and ends the drag.
// One press of the fire key with a knife in the hand runs playerUsedOn, then the knife's playerHandUse_LMB, which slices
// what the interaction trace is on, then the swing, whose addDamage a host's Erie, chopped by then, never gets.
// A guest's pick-up is the host's run of that body on the guest's puppet (coop/creatures/erie_carry).
// A guest's feed is asked for a held thing its own copy would take, and the thing leaves the guest's hand at that press,
// where the body's own destroy takes it. The guest keeps the hand's record until the host's word: an eaten feed ends the
// record, and every other end gives the thing back.

#include "coop/props/prop_act_erie.h"

#include "coop/creatures/erie_carry.h"
#include "coop/creatures/hit_target_creature.h"   // the act of a swing: a press that cuts sends no hit
#include "coop/creatures/served_player.h"
#include "coop/dev/erie_red.h"
#include "coop/element/element.h"
#include "coop/net/blob_chunks.h"          // Fnv64
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/trash_channel.h"      // ClientCarryEid
#include "coop/requester_feedback/requester_feedback.h"   // the game's refusal cue

#include "prop_act_kit.h"  // co-located private header: ZeroFrom

#include "ue_wrap/actors/creature_body.h"
#include "ue_wrap/actors/food.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/miner.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/engine_component.h"   // ReadComponentVisible
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include "l10n/l10n.h"

#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace coop::prop_act_erie {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace HC = coop::hand_carry;
namespace SR = ue_wrap::save_record;
namespace Inv = ue_wrap::inventory;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace SV = coop::served_player;
namespace ER = coop::dev::erie_red;
using coop::prop_act_host::Tally;
using Red = coop::dev::erie_red::Red;

UE_FACT_FN(kRowAction, "prop_act_erie", L"eriePlushLive_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowUsedOn, "prop_act_erie", L"eriePlushLive_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowSlice, "prop_act_erie", L"eriePlushLive_C", L"slice", Declared);
UE_FACT_FN(kRowCollect, "prop_act_erie", L"erieDrag_C", L"playerTryToCollect", Declared);
constexpr int kTagAction = 0x45524931, kTagUsedOn = 0x45524932, kTagSlice = 0x45524933,
              kTagCollect = 0x45524934;   // 'ERI1'..'ERI4'

constexpr uint8_t kActionPickUp = 7;
constexpr uint64_t kFeedLatchMs = 10000;   // as long as an ask waits for its reply (prop_act_replay.cpp kReplyWaitMs)
constexpr size_t kFeedBytes = 13;          // op, the press number (4), the hash (8)
constexpr uint8_t kFed = 1;                // the answer's detail byte: the host's Erie ate the feed's item
constexpr const wchar_t* kLiving[] = {L"eriePlushLive_C", L"eriePlushLive_evil_C", L"eriePlushLive_good_C", nullptr};
constexpr const wchar_t* kKnife = L"prop_knife_C";
constexpr const wchar_t* kRitualKnife = L"prop_ritualKnife_C";

dev::Counts g_counts;
int g_said = 0;   // the asks' and refusals' lines, bounded per session

bool Say() { return ++g_said <= 32; }

const char* NameOf(Op op) { return op == Op::Feed ? "feed" : op == Op::Cut ? "cut" : "pick-up"; }

uint64_t HashOf(const std::wstring& cls, const std::wstring& name) {
    std::wstring both = cls;
    both.push_back(L'\0');
    both += name;
    return coop::blob_chunks::Fnv64(reinterpret_cast<const uint8_t*>(both.data()), both.size() * sizeof(wchar_t));
}

uint32_t NumberOf(const PF::Verb& v) {
    uint32_t n = 0;
    std::memcpy(&n, v + 1, sizeof(n));
    return n;
}

uint64_t HashIn(const PF::Verb& v) {
    uint64_t h = 0;
    std::memcpy(&h, v + 5, sizeof(h));
    return h;
}

// ---- the client's half ----

// The feed in flight, one at a time. `gone` says its item left the hand at the press, and `item` is the hand's record
// then, which every end but an eating writes back.
struct Kept {
    uint32_t number = 0;   // the press it was asked at, 0 for none
    uint64_t sentMs = 0;
    bool gone = false;
    Inv::EquipRecord item;
};
Kept g_kept;
std::vector<Inv::EquipRecord> g_owed;   // items given back to a hand that held another: they wait for an empty one
uint32_t g_number = 0;
bool g_holdConsume = false;   // the drill's

// The session, when `copy` is this client's mirror of a host element; null on the host, with no link, and for a copy the
// host does not own, whose verbs are the game's.
N::Session* ClientFor(void* copy, EL::ElementType type, EL::ElementId& eid) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() != N::Role::Client || !copy) return nullptr;
    return PF::SharedTarget(copy, type, eid) ? s : nullptr;
}

bool Send(void* erie, EL::ElementId eid, Op op, uint32_t number, uint64_t hash) {
    RQ::Pending p;
    p.eid = static_cast<uint32_t>(eid);
    p.row = RQ::kFamily;
    p.target.Set(erie);
    p.verb[0] = static_cast<char>(op);
    std::memcpy(p.verb + 1, &number, sizeof(number));
    std::memcpy(p.verb + 5, &hash, sizeof(hash));
    if (!RQ::Ask(p, N::PropActFamily::Erie)) return false;
    ++g_counts.asked[static_cast<int>(op)];
    if (Say())
        UE_LOGI("prop_act_erie: CLIENT a %s of the Erie eid %u is asked of the host",
                NameOf(op), static_cast<unsigned>(p.eid));
    return true;
}

// The held item's record as a give-back writes it: the hand slot's, its data the actor's own where that capture works
// (a held item's later changes are not in the slot). False when the slot does not read or names no class.
bool ReadHeld(void* held, Inv::EquipRecord& out) {
    if (!Inv::ReadHold(out) || out.data.className.empty()) return false;
    if (std::optional<HC::Capture> c = HC::CaptureHeld(held)) out.data = std::move(c->record);
    return true;
}

// The item goes into the empty hand. Nothing is written over a hand slot that still holds a record.
bool IntoHand(void* local, const Inv::EquipRecord& item) {
    Inv::EquipRecord now;
    if (!Inv::ReadHold(now) || !now.data.className.empty() || !Inv::WriteHold(item)) return false;
    if (!E::CallMainPlayerUpdateHold(local) || !HC::LocalHeld())
        UE_LOGW("prop_act_erie: CLIENT the unfed item is in the hand slot and did not come into the hand yet");
    return true;
}

// The item of a feed the Erie did not eat goes back into the empty hand. While the hand holds another item it stays owed:
// taking an item into the hand starts the arms' montage, and the game drops nothing until that ends.
void GiveBack(Inv::EquipRecord item) {
    if (ER::Is(Red::NoBack)) return;   // [dev] red noback
    void* const local = coop::players::Registry::Get().Local();
    const bool back = local && R::IsLive(local) && !HC::LocalHeld() && IntoHand(local, item);
    if (!back) g_owed.push_back(std::move(item));
    if (Say())
        UE_LOGI("prop_act_erie: CLIENT the unfed item %s", back ? "is given back into the hand" : "waits for an empty hand");
}

// The newest owed item, once the hand is empty. The hand is read only while an item is owed.
void PayOwed() {
    void* const local = coop::players::Registry::Get().Local();
    if (!local || !R::IsLive(local) || HC::LocalHeld() || !IntoHand(local, g_owed.back())) return;
    g_owed.pop_back();
    UE_LOGI("prop_act_erie: CLIENT the owed item is given back into the hand");
}

// The record is taken out before the item goes back, so nothing that runs under the give-back finds it.
void EndKept(bool eaten) {
    Kept kept = std::move(g_kept);
    g_kept = Kept{};
    if (!kept.number || !kept.gone) return;
    if (eaten) ++g_counts.consumed;
    else GiveBack(std::move(kept.item));
}

// A feed no answer reached within its bound gives its item back and lets the next press through.
void ExpireKept(uint64_t now) {
    if (!g_kept.number || now - g_kept.sentMs <= kFeedLatchMs) return;
    UE_LOGW("prop_act_erie: CLIENT the feed %u had no answer in %llu ms", static_cast<unsigned>(g_kept.number),
            static_cast<unsigned long long>(now - g_kept.sentMs));
    EndKept(false);
}

// The feed of `held`, its ask carrying `hash` (the held item's own, or a drill's other one). The hold goes ahead of the
// ask on the one ordered lane, and the item leaves the hand only once the ask is sent.
bool AskFeed(N::Session& s, void* erie, EL::ElementId eid, void* local, void* held, uint64_t hash) {
    if (g_kept.number) {   // a feed past its bound ends in Tick, never under a press that has read the hand
        if (void* const cue = coop::requester_feedback::DenyCue()) E::PlaySound2D(local, cue, 1.f, 1.f, 0.f, true);
        return false;
    }
    coop::hand_item::AnnounceHeldNow(s, local, held);
    Inv::EquipRecord item;
    if (!ReadHeld(held, item)) {
        if (Say()) UE_LOGW("prop_act_erie: CLIENT a feed is not asked: the hand slot does not read");
        return false;
    }
    if (++g_number == 0) ++g_number;
    if (!Send(erie, eid, Op::Feed, g_number, hash)) return false;
    g_kept = Kept{g_number, N::NowMs(), false, std::move(item)};
    if (g_holdConsume || ER::Is(Red::LetGo)) return true;
    g_kept.gone = E::DestroyActor(held);
    if (!g_kept.gone) UE_LOGW("prop_act_erie: CLIENT the fed item did not leave the hand");
    return true;
}

// The item the player's hand holds, as the Erie's feed reads it (holding_actor); null when the hand is empty.
void* HeldItemActor(void* local) {
    std::wstring hold;
    void* held = nullptr;
    if (!local || !ue_wrap::miner::ReadHold(local, hold, held) || !held) return nullptr;
    return coop::hand_item::IsLocalHandViewActor(held) ? held : nullptr;
}

// Whether this guest's own eyes say the Erie would take `held`, a prop (HeldItemActor's own test): the body takes a food,
// or any prop when it is a super eater, and nothing while it eats. `state` is not written on a copy, so the food the copy
// holds up says it eats.
bool WouldTake(void* erie, void* held) {
    void* const meal = ue_wrap::creature_body::ComponentOf(erie, L"cheesecube");
    bool eating = false;
    if (meal && E::ReadComponentVisible(meal, eating) && eating) return false;
    static R::BoolOffset sSuperEater{L"superEater"};
    int32_t off = 0;
    uint8_t mask = 0;
    if (sSuperEater.Of(erie, off, mask) && (static_cast<const uint8_t*>(erie)[off] & mask) != 0) return true;
    return ue_wrap::food::HasFoodRow(held);
}

sg::Verdict PreUsedOn(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    N::Session* const s = ClientFor(c.object, EL::ElementType::Npc, eid);
    if (!s) return sg::Verdict::Run;
    if (ER::Is(Red::NoAsk)) return sg::Verdict::Cancel;
    static R::ParamOffset sPlayer{L"player"};
    const int32_t off = sPlayer.Of(c.function);
    void* const local = coop::players::Registry::Get().Local();
    if (!local || off < 0 || !c.locals || *reinterpret_cast<void* const*>(c.locals + off) != local)
        return sg::Verdict::Cancel;
    // Where the game's body would do nothing (an empty hand, no food, an Erie that eats), nothing is asked and the item stays.
    void* const held = HeldItemActor(local);
    if (held && WouldTake(c.object, held))
        AskFeed(*s, c.object, eid, local, held,
                HashOf(R::ClassNameOf(held), ue_wrap::prop::GetPropNameString(held)));
    return sg::Verdict::Cancel;
}

// Whether this press's knife slices `erie`: the hand holds a knife and the interaction trace, which the knife reads, is
// on it.
bool KnifeCuts(void* local, void* erie) {
    void* const held = HeldItemActor(local);
    if (!held || E::ReadMainPlayerHitActor(local) != erie) return false;
    const std::wstring cls = R::ClassNameOf(held);
    return coop::hand_item::ClassNameIsA(cls, kKnife) || coop::hand_item::ClassNameIsA(cls, kRitualKnife);
}

// A press that cuts is the cut's act: the hit lane sends nothing of its swing.
bool SwingIsACut(void* creature) {
    if (ER::Is(Red::SwingBoth)) return false;
    void* const local = coop::players::Registry::Get().Local();
    return local && KnifeCuts(local, creature) &&
           coop::hand_item::ClassNameIsA(R::ClassNameOf(creature), kLiving[0]);
}

void InstallActOfSwing() { coop::hit_target_creature::SetActOfSwing(&SwingIsACut); }

sg::Verdict PreSlice(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    N::Session* const s = ClientFor(c.object, EL::ElementType::Npc, eid);
    if (!s) return sg::Verdict::Run;
    if (ER::Is(Red::NoAsk)) return sg::Verdict::Cancel;
    void* const local = coop::players::Registry::Get().Local();
    if (void* const held = HeldItemActor(local)) coop::hand_item::AnnounceHeldNow(*s, local, held);
    Send(c.object, eid, Op::Cut, 0, 0);
    return sg::Verdict::Cancel;
}

// A carry this client refuses by itself: nothing is asked.
sg::Verdict RefuseCarry(const sg::Call& c, EL::ElementType type) {
    EL::ElementId eid = EL::kInvalidId;
    if (!ClientFor(c.object, type, eid) || ER::Is(Red::Collect)) return sg::Verdict::Run;
    ++g_counts.refusedCarry;
    coop::hint_feed::Say(std::string(l10n::T("You can't carry the Erie.")), coop::hint_feed::Kind::Refusal);
    if (Say())
        UE_LOGI("prop_act_erie: CLIENT a pick-up of the Erie eid %u is refused: the Erie is the host's",
                static_cast<unsigned>(eid));
    return sg::Verdict::Cancel;
}

// Whether this player already grips or carries something: the game's own pick-up is the empty grip's.
bool GripIsFull() {
    void* const local = coop::players::Registry::Get().Local();
    E::MainPlayerGrabState hands{};
    return !local || !E::ReadMainPlayerGrabState(local, hands) || (hands.grabbingActor && R::IsLive(hands.grabbingActor)) ||
           coop::trash_channel::ClientCarryEid() != EL::kInvalidId || coop::erie_carry::CarriedEid() != 0;
}

sg::Verdict PreAction(const sg::Call& c) {
    static R::ParamOffset sAction{L"action"};
    const int32_t off = sAction.Of(c.function);
    // The body acts on the pick-up alone; every other action is its own no-op.
    if (off < 0 || !c.locals || c.locals[off] != kActionPickUp) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    N::Session* const s = ClientFor(c.object, EL::ElementType::Npc, eid);
    if (!s || ER::Is(Red::Collect)) return sg::Verdict::Run;
    if (GripIsFull()) return RefuseCarry(c, EL::ElementType::Npc);
    if (!ER::Is(Red::NoAsk)) Send(c.object, eid, Op::Take, 0, 0);
    return sg::Verdict::Cancel;
}

// The drag is a world actor, not the Erie's element type.
sg::Verdict PreCollect(const sg::Call& c) { return RefuseCarry(c, EL::ElementType::WorldActor); }

void OnReply(uint32_t, const PF::Verb& verb, bool granted) {
    const int op = static_cast<uint8_t>(verb[0]);
    if (op < 1 || op >= kOps) return;
    g_counts.lastGranted = granted;
    ++g_counts.replies[op];
}

// Every answer of the family's, told after OnReply: a feed's record ends here, dropped when the host's Erie ate the item
// and written back for any other answer. A grant alone says the body ran, which takes nothing while the Erie eats or of
// an item that is no food.
void OnReplyBytes(uint32_t, const PF::Verb& verb, bool granted, uint8_t detail, uint8_t) {
    g_counts.lastEaten = granted && detail == kFed;
    if (static_cast<uint8_t>(verb[0]) != static_cast<uint8_t>(Op::Feed)) return;
    if (g_kept.number && g_kept.number == NumberOf(verb)) return EndKept(g_counts.lastEaten);
    if (g_counts.lastEaten)
        UE_LOGW("prop_act_erie: CLIENT the host ate the item of a feed %u that was given back: nothing is destroyed",
                static_cast<unsigned>(NumberOf(verb)));
}

// ---- the host's half ----

struct Judged {
    bool valid = false;
    Op op = Op::Feed;
    coop::hand_item::HoldSeen hold;   // a feed's held item, as the hand lane held it when the ask arrived
};
Judged g_judged[N::kMaxPeers];
bool g_fed[N::kMaxPeers] = {};   // the run in hand ate the sender's item, for its answer
bool g_eatsNothing = false;      // the drill's

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

// A refusal of the family's own, counted by its reason and said.
void Note(uint32_t& counter, uint8_t slot, const char* why) {
    ++counter;
    if (Say()) UE_LOGI("prop_act_erie: HOST slot %u's act on the Erie is refused: %s", static_cast<unsigned>(slot), why);
}

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void*) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    const uint8_t byte = static_cast<uint8_t>(req.verb[0]);
    if (byte < 1 || byte >= kOps) return Tally::FitFamilyArg;
    const Op op = static_cast<Op>(byte);
    if (!coop::prop_act_kit::ZeroFrom(req.verb, op == Op::Feed ? kFeedBytes : 1)) return Tally::FitFamilyArg;
    ++g_counts.judged[byte];
    Judged j{true, op, {}};
    // The hand evidence of a feed is the hold the sender announced ahead of this ask, noted as the ask arrived: the item
    // leaves the sender's hand right behind it.
    if (op == Op::Feed) {
        j.hold = coop::prop_act_host::HandAtArrival();
        if (j.hold.cls.empty()) {
            Note(g_counts.refusedHand, slot, "its hand is empty");
            return Tally::FitFamilyHand;
        }
        if (!ER::Is(Red::NoHash) && HashOf(j.hold.cls, j.hold.name) != HashIn(req.verb)) {
            Note(g_counts.refusedHash, slot, "the held item is not the one the feed names");
            return Tally::FitFamilyHand;
        }
        if (!ER::Is(Red::NoSpend) && coop::hand_spend::LeftOf(slot, j.hold.gen, 1) == 0) {
            Note(g_counts.refusedSpent, slot, "that hold was spent already");
            return Tally::FitFamilyRule;
        }
    } else if (op == Op::Cut && !ER::Is(Red::NoTool)) {
        coop::hand_item::ApplyOwedNow(session, slot);
        if (!coop::hand_item::HeldClassIsA(slot, kKnife) && !coop::hand_item::HeldClassIsA(slot, kRitualKnife)) {
            Note(g_counts.refusedHand, slot, "no knife is in its hand");
            return Tally::FitFamilyHand;
        }
    } else if (op == Op::Take) {
        if (const char* const why = coop::erie_carry::Refusal(slot)) {
            Note(g_counts.refusedGrip, slot, why);
            return Tally::FitFamilyHand;
        }
    }
    if (!coop::prop_act_judge::TakeBudget(req.family, slot)) return Tally::FitFamilyBudget;
    g_judged[slot] = j;
    return std::nullopt;
}

// While the host's Erie runs a guest's feed, its reads of player 0 answer that guest's puppet: the turn to the feeder
// after eating is made inside the same call. Every way out ends the record.
struct ServedFeeder {
    ServedFeeder(void* erie, uint8_t slot) : erie_(erie) {
        if (ER::Is(Red::NoServe)) return;  // [dev] red noserve
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
        if (rp && rp->valid() && rp->HasPose() && SV::Serve(erie, slot, SV::kPlayerPawn)) return;
        static bool said = false;
        if (said) return;
        said = true;
        UE_LOGW("prop_act_erie: HOST the Erie's player reads cannot answer slot %u: it turns to the host after its meal",
                static_cast<unsigned>(slot));
    }
    ~ServedFeeder() { SV::Unserve(erie_); }
    ServedFeeder(const ServedFeeder&) = delete;
    ServedFeeder& operator=(const ServedFeeder&) = delete;

private:
    void* erie_;
};

// The Erie's own playerUsedOn with a copy of the asker's item in the puppet's hand. The hold is spent only once the copy
// is eaten, in this same call. A body that takes nothing (the Erie still eating, no food) ran and returned in silence, as
// in the game: that spends nothing and is no refusal. False when the body could not run at all.
bool RunFeed(uint8_t slot, void* erie, void* puppet, const Judged& j) {
    SR::SaveRecord record;
    record.className = j.hold.cls;
    record.names = {{j.hold.name}};
    HC::HandScope hand(slot, record);
    E::MainPlayerGrabState gs{};
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(erie), L"playerUsedOn"));
    const ServedFeeder served(erie, slot);
    if (!hand.ok() || !E::ReadMainPlayerGrabState(puppet, gs) || !f.valid() || !f.Set<void*>(L"player", puppet) ||
        !f.Set<void*>(L"holdObject", gs.holdingActor) ||
        !f.Set<R::FName>(L"holdPropName", ue_wrap::fname_utils::StringToFName(j.hold.name)) || !ue_wrap::Call(erie, f)) {
        Note(g_counts.refusedCarried, slot, "its item could not be carried to the Erie");
        return false;
    }
    if (!hand.Consumed()) {
        ++g_counts.untaken;
        if (Say()) UE_LOGI("prop_act_erie: HOST slot %u's feed ran and the Erie took nothing", static_cast<unsigned>(slot));
        return true;
    }
    g_fed[slot] = true;
    if (coop::hand_spend::SpendOf(slot, j.hold.gen, 1)) ++g_counts.spends;
    else UE_LOGW("prop_act_erie: HOST slot %u's item was eaten and no use of its hold was left to spend",
                 static_cast<unsigned>(slot));
    return true;
}

bool ApplyHostRun(N::Session& session, uint8_t slot, const N::PropActRequestPayload&, void* erie) {
    if (!InRoster(slot)) return false;
    g_fed[slot] = false;   // an earlier ask's word never answers this one
    if (!g_judged[slot].valid) return false;
    const Judged j = g_judged[slot];
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const puppet = rp && rp->valid() ? rp->GetActor() : nullptr;
    if (!puppet) return false;
    bool ran = false;
    if (j.op == Op::Feed) {
        ran = g_eatsNothing || RunFeed(slot, erie, puppet, j);   // [dev] the feed-kept arms: granted, nothing eaten
    } else if (j.op == Op::Take) {
        ran = coop::erie_carry::TakeUp(session, slot, erie);
    } else {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(erie), L"slice"));
        ran = f.valid() && ue_wrap::Call(erie, f);
    }
    if (ran && (j.op != Op::Feed || g_fed[slot])) {
        ++g_counts.ran[static_cast<int>(j.op)];
        UE_LOGI("prop_act_erie: HOST ran slot %u's %s on the Erie", static_cast<unsigned>(slot),
                NameOf(j.op));
    }
    return ran;
}

void ReplyBytes(uint8_t slot, uint8_t& detail, uint8_t&) {
    if (InRoster(slot)) detail = g_fed[slot] ? kFed : 0;
}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}
void OnPeerGone(uint8_t slot) { OnRelease(slot); }
void OnDisconnect() {
    for (Judged& j : g_judged) j = Judged{};
    EndKept(false);   // the link ends with a feed unanswered: its item goes back while the player's body stands
    if (!g_owed.empty())
        UE_LOGE("prop_act_erie: CLIENT the link ended with %zu unfed item(s) still owed: lost", g_owed.size());
    g_owed.clear();   // the next session is another world's hand
    g_number = 0;
    g_holdConsume = g_eatsNothing = false;
    g_counts = dev::Counts{};
    g_said = 0;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowAction, kTagAction, &PreAction, "pick-up of the Erie",
     "a client's pick-up of the Erie runs on its own copy: a dead item for it, and the host keeps its Erie"},
    {kRowUsedOn, kTagUsedOn, &PreUsedOn, "feed of the Erie",
     "a client's feed of the Erie is eaten by its own copy alone"},
    {kRowSlice, kTagSlice, &PreSlice, "cut of the Erie", "a client's cut ends its own copy of the Erie alone"},
    {kRowCollect, kTagCollect, &PreCollect, "collect of the Erie's drag",
     "a client's collect of a drag runs on its own copy: a dead item for it, and the host keeps its drag"}};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Erie),
    .name = "erie",
    .target = EL::ElementType::Npc,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onRelease = &OnRelease,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 4.0f},
    .queueDepth = 8,
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,
    .targetClasses = kLiving,
    .ignoresHold = true,
    .onReply = &OnReply,
    .notesHand = true,
    .replyBytes = &ReplyBytes,
    .onReplyBytes = &OnReplyBytes,
    .install = &InstallActOfSwing};
const PF::Registrar kRegister(kFamily);

}  // namespace

void Tick() {
    if (g_kept.number) ExpireKept(N::NowMs());
    if (!g_owed.empty()) PayOwed();
}

namespace dev {

const Counts& Read() { return g_counts; }
size_t Owed() { return g_owed.size(); }
void HoldConsume(bool on) { g_holdConsume = on; }
void HostEatsNothing(bool on) { g_eatsNothing = on; }

bool ForgeFeed(void* erie, const wchar_t* cls, const wchar_t* name) {
    EL::ElementId eid = EL::kInvalidId;
    N::Session* const s = ClientFor(erie, EL::ElementType::Npc, eid);
    void* const local = coop::players::Registry::Get().Local();
    void* const held = HeldItemActor(local);
    return s && held && AskFeed(*s, erie, eid, local, held, HashOf(cls, name));
}

}  // namespace dev

}  // namespace coop::prop_act_erie
