// coop/props/prop_act_easter.cpp -- see coop/props/prop_act_easter.h.
//
// 0.9.0n ominousBunny_C. playerUsedOn returns once every egg is in, and for anything but a prop_easteregg_bunnyOwn_C. An egg
// whose `name` is among requiredEggs is destroyed and its name taken out; any other stays, and the bunny says it has it. fin
// and CustomEvent end the first talk and a repeat, finishTalking_eggsCollected its goodbye.

#include "coop/props/prop_act_easter.h"

#include "coop/dev/easter_red.h"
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
#include "coop/world/easter_sync.h"

#include "prop_act_kit.h"  // co-located private header: Ask, ZeroFrom, Linked, HostRunScope

#include "ue_wrap/actors/ominous_bunny.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <optional>
#include <string>
#include <utility>

namespace coop::prop_act_easter {
namespace {

namespace N  = coop::net;
namespace B  = ue_wrap::ominous_bunny;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace HC = coop::hand_carry;
namespace HI = coop::hand_item;
namespace K  = coop::prop_act_kit;
namespace PF = coop::prop_act_families;
using coop::dev::easter_red::Red;
using coop::prop_act_host::Tally;
using ue_wrap::component_calls::CallParamlessNamed;
using B::Talk;

constexpr const wchar_t* kBunny[] = {L"ominousBunny_C", nullptr};
constexpr uint64_t kGiveWaitMs = 10000;   // as long as an ask waits for its reply (prop_act_replay.cpp kReplyWaitMs)
constexpr uint8_t kTaken = 1;             // the answer's detail byte: the bunny took the egg

// CLIENT: the egg given and not answered yet, one at a time.
struct Given {
    HC::Pledge egg;
    uint64_t sentMs = 0;   // 0: none
};
Given g_given;

// HOST: what the judge read, for the run of the same request.
struct Judged {
    Act act = Act::Count;
    HI::HoldSeen hold;   // a Give's egg, as the hand held it when the ask arrived
};
Judged g_judged[N::kMaxPeers];
bool g_taken[N::kMaxPeers] = {};   // the run in hand took the sender's egg, for its answer

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* bunny) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    const uint8_t byte = static_cast<uint8_t>(req.verb[0]);
    if (byte < 1 || byte >= static_cast<uint8_t>(Act::Count) || !K::ZeroFrom(req.verb, 1)) return Tally::FitFamilyArg;
    Judged j{static_cast<Act>(byte), {}};
    if (B::Hidden(bunny)) return Tally::FitFamilyRule;   // an eaten egg hid it: the angry one is out
    switch (j.act) {
    case Act::TalkEnded: if (B::SpawnedEggs(bunny)) return Tally::FitFamilyRule; break;
    case Act::Repeated:  if (!B::TalkActive(bunny, Talk::Repeat)) return Tally::FitFamilyRule; break;
    case Act::Goodbye:   if (!B::CollectedEggs(bunny)) return Tally::FitFamilyRule; break;
    case Act::Give:
        if (B::CollectedEggs(bunny)) return Tally::FitFamilyRule;
        j.hold = coop::prop_act_host::HandAtArrival();
        if (j.hold.cls.empty() || !HI::ClassNameIsA(j.hold.cls, B::kEggClass)) return Tally::FitFamilyHand;
        if (coop::hand_spend::LeftOf(slot, j.hold.gen, 1) == 0) return Tally::FitFamilyHand;   // that egg was taken
        break;
    default: return Tally::FitFamilyArg;
    }
    if (!coop::prop_act_judge::TakeBudget(req.family, slot)) return Tally::FitFamilyBudget;
    g_judged[slot] = std::move(j);
    return std::nullopt;
}

// The bunny's own playerUsedOn with a copy of the guest's egg in its puppet's hand.
bool RunGive(uint8_t slot, void* bunny, const HI::HoldSeen& hold) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const puppet = rp && rp->valid() ? rp->GetActor() : nullptr;
    if (!puppet) return false;
    ue_wrap::save_record::SaveRecord record;
    record.className = hold.cls;
    record.names = {{hold.name}};
    HC::HandScope hand(slot, record);
    E::MainPlayerGrabState gs{};
    if (!hand.ok() || !E::ReadMainPlayerGrabState(puppet, gs) ||
        !ue_wrap::prop_use::CallPlayerUsedOn(bunny, puppet, nullptr, {}, nullptr, gs.holdingActor,
                                             ue_wrap::fname_utils::StringToFName(hold.name))) {
        UE_LOGW("prop_act_easter: HOST slot %u's egg could not be carried to the bunny", static_cast<unsigned>(slot));
        return false;
    }
    g_taken[slot] = hand.Consumed();
    if (g_taken[slot]) coop::hand_spend::SpendOf(slot, hold.gen, 1);
    // Its graph speaks the reply to this machine's player, wherever that player is.
    if (!coop::easter_sync::HeardHere(bunny))
        for (const Talk t : {Talk::GotReply, Talk::ExistsReply, Talk::Collected}) B::StopTalk(bunny, t);
    return true;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload&, void* bunny) {
    if (!InRoster(slot)) return false;
    g_taken[slot] = false;   // an earlier ask's word never answers this one
    const Judged j = std::exchange(g_judged[slot], Judged{});
    const K::HostRunScope running;
    bool ran = false;
    switch (j.act) {
    case Act::TalkEnded: ran = CallParamlessNamed(bunny, L"fin"); break;
    case Act::Repeated:  ran = CallParamlessNamed(bunny, L"CustomEvent"); break;
    case Act::Give:      ran = RunGive(slot, bunny, j.hold); break;
    case Act::Goodbye:   ran = CallParamlessNamed(bunny, L"finishTalking_eggsCollected"); break;
    default: return false;
    }
    UE_LOGI("prop_act_easter: HOST slot %u's act %u on the bunny (ran=%d, egg taken %d)", static_cast<unsigned>(slot),
            static_cast<unsigned>(j.act), ran ? 1 : 0, g_taken[slot] ? 1 : 0);
    return ran;
}

void ReplyBytes(uint8_t slot, uint8_t& detail, uint8_t&) {
    if (InRoster(slot)) detail = g_taken[slot] ? kTaken : 0;
}

// CLIENT: the answer to a Give. The egg the bunny took leaves the hand; any other stays in it.
void OnReplyBytes(uint32_t, const PF::Verb& verb, bool granted, uint8_t detail, uint8_t) {
    if (static_cast<Act>(static_cast<uint8_t>(verb[0])) != Act::Give) return;
    const Given given = std::exchange(g_given, Given{});
    if (!given.sentMs || !granted || detail != kTaken || coop::dev::easter_red::Is(Red::Keep)) return;
    HC::OnConsumed(given.egg);
}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}
void OnPeerGone(uint8_t slot) { OnRelease(slot); }
void OnDisconnect() {
    for (Judged& j : g_judged) j = Judged{};
    g_given = Given{};
}

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::EasterBunny),
    .name = "easter bunny",
    .target = EL::ElementType::WorldActor,
    .apply = PF::Apply::HostRun,
    .watches = nullptr,   // coop/world/easter_sync watches the bunny's bodies, on both roles
    .watchCount = 0,
    .judge = &Judge,
    .onRelease = &OnRelease,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 4.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = 800.0f,    // a talk is heard and an egg given from around the bunny
    .targetClasses = kBunny,
    .ignoresReservation = true,
    .ignoresHold = true,
    .notesHand = true,
    .replyBytes = &ReplyBytes,
    .onReplyBytes = &OnReplyBytes};
const PF::Registrar kRegister(kFamily);

}  // namespace

bool Ask(Act act, void* bunny, void* egg) {
    if (coop::dev::easter_red::Is(Red::Ask)) return false;
    N::Session* const s = K::Linked();
    if (!s || s->role() != N::Role::Client) return false;
    Given given;
    if (act == Act::Give) {
        if (!egg || (g_given.sentMs && N::NowMs() - g_given.sentMs < kGiveWaitMs)) return false;
        std::optional<HC::Capture> c = HC::CaptureHeld(egg);
        if (!c) {
            UE_LOGW("prop_act_easter: CLIENT the held egg's record does not read -- not asked");
            return false;
        }
        given = Given{std::move(c->pledge), N::NowMs()};
        HI::AnnounceHeldNow(*s, coop::players::Registry::Get().Local(), egg);   // the hold goes ahead of the ask
    }
    const bool sent = K::Ask(bunny, EL::ElementType::WorldActor, N::PropActFamily::EasterBunny, static_cast<uint8_t>(act));
    if (sent && act == Act::Give) g_given = std::move(given);
    UE_LOGI("prop_act_easter: CLIENT act %u on the bunny asked of the host (sent=%d)", static_cast<unsigned>(act), sent ? 1 : 0);
    return sent;
}

}  // namespace coop::prop_act_easter
