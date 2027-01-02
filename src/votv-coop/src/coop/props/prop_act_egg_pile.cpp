// coop/props/prop_act_egg_pile.cpp -- see coop/props/prop_act_egg_pile.h.
//
// 0.9.0n wolfgangEggs_C. playerUsedOn returns unless `eggermaster.a` is above 0 and the player's holding_actor is a prop with
// a row in list_food; it takes ten times the food's worth from `a`, destroys the held actor and plays `eat` with no place.
// After a Delay of 1 s, if `a` fell below 0, it bears a prop_wgegg_C and throws it at GetPlayerCameraManager(0)'s place.

#include "coop/props/prop_act_egg_pile.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/served_player.h"
#include "coop/element/element.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"

#include "prop_act_kit.h"  // co-located private header: Ask, Comp, FloatAt, ZeroFrom, Linked, HostRunScope

#include "ue_wrap/actors/food.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <cstring>
#include <optional>
#include <string>
#include <utility>

namespace coop::prop_act_egg_pile {
namespace {

namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace HC = coop::hand_carry;
namespace HI = coop::hand_item;
namespace K  = coop::prop_act_kit;
namespace PF = coop::prop_act_families;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace sg = ue_wrap::script_gate;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowFeed, "prop_act_egg_pile", L"wolfgangEggs_C", L"playerUsedOn", Declared);
constexpr int kTagFeed = 0x45474750;      // 'EGGP'

constexpr const wchar_t* kPile[] = {L"wolfgangEggs_C", nullptr};
constexpr uint8_t kOpFeed = 1;
constexpr uint8_t kAte = 1;               // the answer's detail byte: the pile ate the food
constexpr size_t kNumberAt = 4;           // the feed's number, in the verb's bytes 4 to 7
constexpr uint64_t kAnswerWaitMs = 10000; // as long as an ask waits for its reply (prop_act_replay.cpp kReplyWaitMs)

// CLIENT: the food given and not answered yet, one at a time.
struct Given {
    HC::Pledge food;
    uint32_t number = 0;   // 0: none; the answer to another feed's number leaves this one standing
    uint64_t sentMs = 0;
};
Given g_given;
uint32_t g_number = 0;     // CLIENT: the last feed's
DevCounts g_dev;

// HOST: the food each judged ask rests on, as the hand held it when the ask arrived, for the run of the same ask.
HI::HoldSeen g_judged[N::kMaxPeers];
bool g_ate[N::kMaxPeers] = {};   // the run in hand ate the sender's food, for its answer

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

// [dev] egg_pile_red: one part of the lane left out, which the drill must meet.
bool Red(const char* arm) {
    static const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::egg_pile_red);
    return s == arm;
}

uint32_t NumberOf(const PF::Verb& v) {
    uint32_t n = 0;
    std::memcpy(&n, v + kNumberAt, sizeof(n));
    return n;
}

// The op, three zeros, the number, then zeros.
bool VerbIsWhole(const PF::Verb& v) {
    for (size_t i = 1; i < kNumberAt; ++i)
        if (v[i] != 0) return false;
    return v[0] == static_cast<char>(kOpFeed) && K::ZeroFrom(v, kNumberAt + sizeof(uint32_t));
}

// ---- the client's half ----

void AskFeed(N::Session& s, void* pile, void* held) {
    if (g_given.number && N::NowMs() - g_given.sentMs < kAnswerWaitMs) return;   // one feed at a time
    std::optional<HC::Capture> c = HC::CaptureHeld(held);
    if (!c) {
        UE_LOGW("prop_act_egg_pile: CLIENT the held food's record does not read -- not asked");
        return;
    }
    // One pledged food keeps its number when it is given again, so the late answer of the first is still its own.
    uint32_t number = g_given.number && g_given.food.actor.Is(held) ? g_given.number : 0;
    if (!number && ++g_number == 0) ++g_number;
    if (!number) number = g_number;
    HI::AnnounceHeldNow(s, coop::players::Registry::Get().Local(), held);   // the hold goes ahead of the ask
    uint8_t arg[kNumberAt - 1 + sizeof(uint32_t)] = {};   // the verb past its op byte
    std::memcpy(arg + kNumberAt - 1, &number, sizeof(number));
    const bool sent = K::Ask(pile, EL::ElementType::WorldActor, N::PropActFamily::EggPile, kOpFeed, arg, sizeof(arg));
    if (sent) {
        ++g_dev.asked;
        g_given = Given{std::move(c->pledge), number, N::NowMs()};
    }
    UE_LOGI("prop_act_egg_pile: CLIENT a feed of the egg pile asked of the host (sent=%d)", sent ? 1 : 0);
}

// A press with something in the hand. HOST: its own feed, whose egg is the host's again. CLIENT: a shared copy's body never
// runs; where the game would take nothing (no food in the hand), nothing is asked.
sg::Verdict PreFeed(const sg::Call& c) {
    N::Session* const s = K::Linked();
    if (!s) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) {
        if (!K::InHostRun()) SP::Unserve(c.object);
        return sg::Verdict::Run;
    }
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::WorldActor, eid)) return sg::Verdict::Run;
    void* const local = coop::players::Registry::Get().Local();
    void* const held = HC::LocalHeld();
    if (!local || K::ObjectParam(c, L"player") != local || !held || !ue_wrap::food::HasFoodRow(held))
        return sg::Verdict::Cancel;
    if (!Red("ask")) AskFeed(*s, c.object, held);
    return sg::Verdict::Cancel;
}

// The food the pile ate leaves the hand; any other answer leaves it there.
void OnReplyBytes(uint32_t, const PF::Verb& verb, bool granted, uint8_t detail, uint8_t) {
    ++g_dev.answered;
    g_dev.ate = granted && detail == kAte;
    if (!g_given.number || g_given.number != NumberOf(verb)) return;   // an earlier feed's answer takes no later food
    const Given given = std::exchange(g_given, Given{});
    if (g_dev.ate && !Red("keep")) HC::OnConsumed(given.food);
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* pile) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = HI::HoldSeen{};
    if (!VerbIsWhole(req.verb)) return Tally::FitFamilyArg;
    const float* const food = FoodOf(NestOf(pile));
    if (!food || !(*food > 0.f)) return Tally::FitFamilyRule;   // no nest, or one about to open: the pile eats nothing
    const HI::HoldSeen& hold = coop::prop_act_host::HandAtArrival();
    if (hold.cls.empty() || hold.name.empty()) return Tally::FitFamilyHand;
    if (coop::hand_spend::LeftOf(slot, hold.gen, 1) == 0) return Tally::FitFamilyHand;   // that food was eaten
    if (!coop::prop_act_judge::TakeBudget(req.family, slot)) return Tally::FitFamilyBudget;
    g_judged[slot] = hold;
    return std::nullopt;
}

// The pile's own playerUsedOn with a copy of the guest's food in its puppet's hand.
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload&, void* pile) {
    if (!InRoster(slot)) return false;
    g_ate[slot] = false;   // an earlier ask's word never answers this one
    const HI::HoldSeen hold = std::exchange(g_judged[slot], HI::HoldSeen{});
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const puppet = rp && rp->valid() ? rp->GetActor() : nullptr;
    if (!puppet || hold.cls.empty()) return false;
    // The egg of this feed is thrown a second from now: at the guest, by the camera read its graph makes then.
    if (!Red("aim") && !SP::Serve(pile, slot, SP::kPlayerCamera))
        UE_LOGW("prop_act_egg_pile: HOST the pile could not be served (its seam is not ready); an egg flies at the host");
    const K::HostRunScope running;
    ue_wrap::save_record::SaveRecord record;
    record.className = hold.cls;
    record.names = {{hold.name}};
    HC::HandScope hand(slot, record);
    E::MainPlayerGrabState gs{};
    if (!hand.ok() || !E::ReadMainPlayerGrabState(puppet, gs) ||
        !ue_wrap::prop_use::CallPlayerUsedOn(pile, puppet, nullptr, {}, nullptr, gs.holdingActor,
                                             ue_wrap::fname_utils::StringToFName(hold.name))) {
        UE_LOGW("prop_act_egg_pile: HOST slot %u's food could not be carried to the pile", static_cast<unsigned>(slot));
        return false;
    }
    g_ate[slot] = hand.Consumed();
    if (g_ate[slot]) coop::hand_spend::SpendOf(slot, hold.gen, 1);
    UE_LOGI("prop_act_egg_pile: HOST slot %u fed the egg pile (eaten %d)", static_cast<unsigned>(slot), g_ate[slot] ? 1 : 0);
    return true;
}

void ReplyBytes(uint8_t slot, uint8_t& detail, uint8_t&) {
    if (InRoster(slot)) detail = g_ate[slot] ? kAte : 0;
}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = HI::HoldSeen{};
}
void OnPeerGone(uint8_t slot) { OnRelease(slot); }
void OnDisconnect() {
    for (HI::HoldSeen& j : g_judged) j = HI::HoldSeen{};
    g_given = Given{};
    g_number = 0;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowFeed, kTagFeed, &PreFeed, "food on Wolfgang's egg pile",
                                  "a guest's food used on Wolfgang's egg pile does nothing"}};
const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::EggPile),
    .name = "egg pile",
    .target = EL::ElementType::WorldActor,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = 1,
    .judge = &Judge,
    .onRelease = &OnRelease,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 4.0f},
    .applyHostRun = &ApplyHostRun,
    .targetClasses = kPile,
    .ignoresReservation = true,
    .ignoresHold = true,
    .notesHand = true,
    .replyBytes = &ReplyBytes,
    .onReplyBytes = &OnReplyBytes};
const PF::Registrar kRegister(kFamily);

}  // namespace

void* NestOf(void* pile) { return pile ? K::Comp(pile, L"eggermaster") : nullptr; }
float* FoodOf(void* nest) { return nest ? K::FloatAt(nest, L"a") : nullptr; }
DevCounts Dev() { return g_dev; }

}  // namespace coop::prop_act_egg_pile
