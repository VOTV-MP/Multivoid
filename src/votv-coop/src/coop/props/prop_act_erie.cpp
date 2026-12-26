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

#include "coop/props/prop_act_erie.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"   // the Erie drill's reds
#include "coop/creatures/hit_target_creature.h"   // the act of a swing: a press that cuts sends no hit
#include "coop/creatures/served_player.h"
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
#include "coop/requester_feedback/requester_feedback.h"   // the game's refusal cue

#include "prop_act_kit.h"  // co-located private header: ZeroFrom

#include "ue_wrap/actors/miner.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include "l10n/l10n.h"

#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace coop::prop_act_erie {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace HC = coop::hand_carry;
namespace SR = ue_wrap::save_record;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace SV = coop::served_player;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowAction, "prop_act_erie", L"eriePlushLive_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowUsedOn, "prop_act_erie", L"eriePlushLive_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowSlice, "prop_act_erie", L"eriePlushLive_C", L"slice", Declared);
UE_FACT_FN(kRowCollect, "prop_act_erie", L"erieDrag_C", L"playerTryToCollect", Declared);
constexpr int kTagAction = 0x45524931, kTagUsedOn = 0x45524932, kTagSlice = 0x45524933,
              kTagCollect = 0x45524934;   // 'ERI1'..'ERI4'

constexpr uint8_t kActionPickUp = 7;
constexpr uint64_t kFeedLatchMs = 10000;   // as long as an ask waits for its reply (prop_act_replay.cpp kReplyWaitMs)
constexpr size_t kMaxPledges = 8;
constexpr size_t kFeedBytes = 13;          // op, the press number (4), the hash (8)
constexpr uint8_t kFed = 1;                // the answer's detail byte: the host's Erie ate the feed's item
constexpr const wchar_t* kLiving[] = {L"eriePlushLive_C", L"eriePlushLive_evil_C", L"eriePlushLive_good_C", nullptr};
constexpr const wchar_t* kKnife = L"prop_knife_C";
constexpr const wchar_t* kRitualKnife = L"prop_ritualKnife_C";

// The drill's reds (config row erie_red), each read on the machine whose half it removes. Never set in play.
enum class Red : uint8_t { Off, NoAsk, NoSpend, NoHash, NoTool, Collect, SwingBoth };
Red RedOf() {
    static const Red red = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::erie_red);
        return v == "noask" ? Red::NoAsk : v == "nospend" ? Red::NoSpend : v == "nohash" ? Red::NoHash
             : v == "notool" ? Red::NoTool : v == "collect" ? Red::Collect
             : v == "swingboth" ? Red::SwingBoth : Red::Off;
    }();
    return red;
}

dev::Counts g_counts;
int g_said = 0;   // the asks' and refusals' lines, bounded per session

bool Say() { return ++g_said <= 32; }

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

struct Pledged {
    uint32_t number = 0;   // the press it was taken at
    HC::Pledge pledge;
};
std::vector<Pledged> g_pledges;
uint32_t g_number = 0;
uint32_t g_latched = 0;       // the number of the feed in flight, 0 for none
uint64_t g_latchedAtMs = 0;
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
                op == Op::Feed ? "feed" : "cut", static_cast<unsigned>(p.eid));
    return true;
}

// The feed of `held`, its ask carrying `hash` (the held item's own, or a drill's other one). The hold goes ahead of the
// ask on the one ordered lane; the pledge names the actor an eating ends.
bool AskFeed(N::Session& s, void* erie, EL::ElementId eid, void* local, void* held, uint64_t hash) {
    const uint64_t now = N::NowMs();
    if (g_latched && now - g_latchedAtMs <= kFeedLatchMs) {
        if (void* const cue = coop::requester_feedback::DenyCue()) E::PlaySound2D(local, cue, 1.f, 1.f, 0.f, true);
        return false;
    }
    coop::hand_item::AnnounceHeldNow(s, local, held);
    if (++g_number == 0) ++g_number;
    if (!Send(erie, eid, Op::Feed, g_number, hash)) return false;
    g_latched = g_number;
    g_latchedAtMs = now;
    if (g_pledges.size() >= kMaxPledges) g_pledges.erase(g_pledges.begin());
    g_pledges.push_back(Pledged{g_number, {{}, R::ClassNameOf(held), ue_wrap::prop::GetPropNameString(held)}});
    g_pledges.back().pledge.actor.Set(held);
    return true;
}

// The item the player's hand holds, as the Erie's feed reads it (holding_actor); null when the hand is empty.
void* HeldItemActor(void* local) {
    std::wstring hold;
    void* held = nullptr;
    if (!local || !ue_wrap::miner::ReadHold(local, hold, held) || !held) return nullptr;
    return coop::hand_item::IsLocalHandViewActor(held) ? held : nullptr;
}

sg::Verdict PreUsedOn(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    N::Session* const s = ClientFor(c.object, EL::ElementType::Npc, eid);
    if (!s) return sg::Verdict::Run;
    if (RedOf() == Red::NoAsk) return sg::Verdict::Cancel;
    static R::ParamOffset sPlayer{L"player"};
    const int32_t off = sPlayer.Of(c.function);
    void* const local = coop::players::Registry::Get().Local();
    if (!local || off < 0 || !c.locals || *reinterpret_cast<void* const*>(c.locals + off) != local)
        return sg::Verdict::Cancel;
    // With an empty hand the game's body does nothing, so nothing is asked.
    void* const held = HeldItemActor(local);
    if (held)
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
    if (RedOf() == Red::SwingBoth) return false;
    void* const local = coop::players::Registry::Get().Local();
    return local && KnifeCuts(local, creature) &&
           coop::hand_item::ClassNameIsA(R::ClassNameOf(creature), kLiving[0]);
}

void InstallActOfSwing() { coop::hit_target_creature::SetActOfSwing(&SwingIsACut); }

sg::Verdict PreSlice(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    N::Session* const s = ClientFor(c.object, EL::ElementType::Npc, eid);
    if (!s) return sg::Verdict::Run;
    if (RedOf() == Red::NoAsk) return sg::Verdict::Cancel;
    void* const local = coop::players::Registry::Get().Local();
    if (void* const held = HeldItemActor(local)) coop::hand_item::AnnounceHeldNow(*s, local, held);
    Send(c.object, eid, Op::Cut, 0, 0);
    return sg::Verdict::Cancel;
}

// The pick-up and the collect are the client's alone to refuse: nothing is asked.
sg::Verdict RefuseCarry(const sg::Call& c, EL::ElementType type) {
    EL::ElementId eid = EL::kInvalidId;
    if (!ClientFor(c.object, type, eid) || RedOf() == Red::Collect) return sg::Verdict::Run;
    ++g_counts.refusedCarry;
    coop::hint_feed::Say(std::string(l10n::T("You can't carry the Erie.")), coop::hint_feed::Kind::Refusal);
    if (Say())
        UE_LOGI("prop_act_erie: CLIENT a pick-up of the Erie eid %u is refused: the Erie is the host's",
                static_cast<unsigned>(eid));
    return sg::Verdict::Cancel;
}

sg::Verdict PreAction(const sg::Call& c) {
    static R::ParamOffset sAction{L"action"};
    const int32_t off = sAction.Of(c.function);
    // The body acts on the pick-up alone; every other action is its own no-op.
    if (off < 0 || !c.locals || c.locals[off] != kActionPickUp) return sg::Verdict::Run;
    return RefuseCarry(c, EL::ElementType::Npc);
}

// The drag is a world actor, not the Erie's element type.
sg::Verdict PreCollect(const sg::Call& c) { return RefuseCarry(c, EL::ElementType::WorldActor); }

void OnReply(uint32_t, const PF::Verb& verb, bool granted) {
    const int op = static_cast<uint8_t>(verb[0]);
    if (op < 1 || op >= kOps) return;
    if (op == static_cast<int>(Op::Feed) && g_latched == NumberOf(verb)) g_latched = 0;
    g_counts.lastGranted = granted;
    ++g_counts.replies[op];
}

// Every answer of the family's, told after OnReply: a feed's pledge ends here, and its item with it only when the host's
// Erie ate it. A grant alone says the body ran, which takes nothing while the Erie eats or of an item that is no food.
void OnReplyBytes(uint32_t, const PF::Verb& verb, bool granted, uint8_t detail, uint8_t) {
    g_counts.lastEaten = granted && detail == kFed;
    if (static_cast<uint8_t>(verb[0]) != static_cast<uint8_t>(Op::Feed)) return;
    const uint32_t number = NumberOf(verb);
    for (auto it = g_pledges.begin(); it != g_pledges.end(); ++it) {
        if (it->number != number) continue;
        const HC::Pledge pledge = it->pledge;
        g_pledges.erase(it);
        if (g_counts.lastEaten && !g_holdConsume && HC::OnConsumed(pledge)) ++g_counts.consumed;
        break;
    }
}

// ---- the host's half ----

struct Judged {
    bool valid = false;
    Op op = Op::Feed;
    std::wstring cls, name;   // a feed's held item, as the hand lane holds it
};
Judged g_judged[N::kMaxPeers];
bool g_fed[N::kMaxPeers] = {};   // the run in hand ate the sender's item, for its answer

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
    Judged j{true, op, {}, {}};
    // The hand evidence is the hold the sender announced ahead of this ask, the owed state applied first.
    if (op == Op::Feed) {
        coop::hand_item::ApplyOwedNow(session, slot);
        j.cls = coop::hand_item::HeldClass(slot);
        j.name = coop::hand_item::HeldName(slot);
        if (j.cls.empty()) {
            Note(g_counts.refusedHand, slot, "its hand is empty");
            return Tally::FitFamilyHand;
        }
        if (RedOf() != Red::NoHash && HashOf(j.cls, j.name) != HashIn(req.verb)) {
            Note(g_counts.refusedHash, slot, "the held item is not the one the feed names");
            return Tally::FitFamilyHand;
        }
        if (RedOf() != Red::NoSpend && coop::hand_spend::Left(slot, 1) == 0) {
            Note(g_counts.refusedSpent, slot, "that hold was spent already");
            return Tally::FitFamilyRule;
        }
    } else if (op == Op::Cut && RedOf() != Red::NoTool) {
        coop::hand_item::ApplyOwedNow(session, slot);
        if (!coop::hand_item::HeldClassIsA(slot, kKnife) && !coop::hand_item::HeldClassIsA(slot, kRitualKnife)) {
            Note(g_counts.refusedHand, slot, "no knife is in its hand");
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
    record.className = j.cls;
    record.names = {{j.name}};
    HC::HandScope hand(slot, record);
    E::MainPlayerGrabState gs{};
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(erie), L"playerUsedOn"));
    const ServedFeeder served(erie, slot);
    if (!hand.ok() || !E::ReadMainPlayerGrabState(puppet, gs) || !f.valid() || !f.Set<void*>(L"player", puppet) ||
        !f.Set<void*>(L"holdObject", gs.holdingActor) ||
        !f.Set<R::FName>(L"holdPropName", ue_wrap::fname_utils::StringToFName(j.name)) || !ue_wrap::Call(erie, f)) {
        Note(g_counts.refusedCarried, slot, "its item could not be carried to the Erie");
        return false;
    }
    if (!hand.Consumed()) {
        ++g_counts.untaken;
        if (Say()) UE_LOGI("prop_act_erie: HOST slot %u's feed ran and the Erie took nothing", static_cast<unsigned>(slot));
        return true;
    }
    g_fed[slot] = true;
    if (coop::hand_spend::Spend(slot, j.cls.c_str(), 1)) ++g_counts.spends;
    else UE_LOGW("prop_act_erie: HOST slot %u's item was eaten and no use of its hold was left to spend",
                 static_cast<unsigned>(slot));
    return true;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload&, void* erie) {
    if (!InRoster(slot)) return false;
    g_fed[slot] = false;   // an earlier ask's word never answers this one
    if (!g_judged[slot].valid) return false;
    const Judged j = g_judged[slot];
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const puppet = rp && rp->valid() ? rp->GetActor() : nullptr;
    if (!puppet) return false;
    bool ran = false;
    if (j.op == Op::Feed) {
        ran = RunFeed(slot, erie, puppet, j);
    } else {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(erie), L"slice"));
        ran = f.valid() && ue_wrap::Call(erie, f);
    }
    if (ran && (j.op != Op::Feed || g_fed[slot])) {
        ++g_counts.ran[static_cast<int>(j.op)];
        UE_LOGI("prop_act_erie: HOST ran slot %u's %s on the Erie", static_cast<unsigned>(slot),
                j.op == Op::Feed ? "feed" : "cut");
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
    g_pledges.clear();
    g_number = g_latched = 0;
    g_latchedAtMs = 0;
    g_holdConsume = false;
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
    .replyBytes = &ReplyBytes,
    .onReplyBytes = &OnReplyBytes,
    .install = &InstallActOfSwing};
const PF::Registrar kRegister(kFamily);

}  // namespace

namespace dev {

const Counts& Read() { return g_counts; }
void HoldConsume(bool on) { g_holdConsume = on; }

bool ForgeFeed(void* erie, const wchar_t* cls, const wchar_t* name) {
    EL::ElementId eid = EL::kInvalidId;
    N::Session* const s = ClientFor(erie, EL::ElementType::Npc, eid);
    void* const local = coop::players::Registry::Get().Local();
    void* const held = HeldItemActor(local);
    return s && held && AskFeed(*s, erie, eid, local, held, HashOf(cls, name));
}

}  // namespace dev

}  // namespace coop::prop_act_erie
