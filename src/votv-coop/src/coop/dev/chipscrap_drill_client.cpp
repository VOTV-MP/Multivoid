// coop/dev/chipscrap_drill_client.cpp -- the CLIENT's half of the chip pile scoop drill, and the joiner's count; see
// coop/dev/chipscrap_drill.h. The scoop walks the game's way: the director walks to a pile, a shovel comes into the hand, the
// camera is turned until the player's own look trace names the pile, and the shovel's own use swings.

#include "chipscrap_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/chip_scrap_sync.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace coop::dev::chipscrap_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace D  = coop::director;
namespace PS = harness::autotest::peer_signal;
namespace CS = coop::chip_scrap_sync;
namespace RF = coop::requester_feedback;

enum class Step { WaitReady, Pick, Walk, Hand, Aim, Swing, Resolve, WaitHost, JoinWord, Gone, Forge, Heard, Done };

struct Client {
    Step step = Step::WaitReady;
    uint64_t stepMs = 0;
    ue_wrap::CachedObjRef pile;
    uint32_t eid = 0;
    ue_wrap::FVector spot{};
    Hood before{};
    CS::Counts counts0{};
    uint64_t sounds0 = 0;
    std::shared_ptr<D::BackgroundWalk> walk;
    D::AimFan fan;
    bool marked = false;      // the swing word is left for the host (once a run)
    uint32_t goneEid = 0;     // forge_gone: the eid of the pile the host destroyed
    bool haveHost = false;
    Hood host{};
};
Client c;

void Go(Step s) {
    c.step = s;
    c.stepMs = Now();
}

bool Bound() { return Now() - c.stepMs > kBoundMs; }

void Invalid(const char* what) {
    Decide(Tag(), kInvalid, "client: %s", what);
    if (c.walk && c.walk->state.load() == 0) D::CancelBackgroundWalk(*c.walk);
    Go(Step::Done);
}

// The player is in its world and its join is over.
bool WorldUp(void* me) {
    return me && coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void Pick(void* me) {
    D::DirectorGoal goal;
    const Arm arm = ArmOf();
    if (!D::PickReachablePile(me, arm == Arm::ForgeFar ? kFarPickMinCm : kPickMinCm, kPickMaxCm, goal)) {
        Invalid("its director found no chip pile whose NavMesh route it can walk (the director said why)");
        return;
    }
    const EL::ElementId eid = EL::Registry::Get().EidForActor(goal.targetActor);
    if (eid == EL::kInvalidId) {
        Invalid("the pile its director picked is bound to no element id");
        return;
    }
    c.eid = static_cast<uint32_t>(eid);
    c.pile.Set(goal.targetActor);
    c.spot = goal.targetPos;
    if (arm == Arm::ForgeFar) {   // the pile stands far beyond reach, and the client stays where it is
        UE_LOGI("[CHIPSCRAP] client: forging an ask for the pile eid=%u at (%.0f,%.0f,%.0f), far from here", c.eid, c.spot.X,
                c.spot.Y, c.spot.Z);
        Go(Step::Hand);
        return;
    }
    UE_LOGI("[CHIPSCRAP] client: walking to the pile eid=%u at (%.0f,%.0f,%.0f)", c.eid, c.spot.X, c.spot.Y, c.spot.Z);
    c.walk = D::StartBackgroundWalk(c.spot, kWalkReachCm, kWalkDeadlineS, /*carry=*/false, goal.targetActor);   // the pile is walked up to, never deleted
    Go(Step::Walk);
}

void Walk() {
    const int st = c.walk ? c.walk->state.load() : 2;
    if (st == 0) return;
    if (st != 1) {
        Invalid("the director's walk to the pile failed or ran out of its deadline");
        return;
    }
    Go(Step::Hand);
}

// The swing word, once: the pile the host judges against, before the swing or the forged ask.
void MarkSwing() {
    if (c.marked) return;
    c.marked = true;
    PS::Mark(kSigSwing, std::to_string(c.eid));
}

// forge_tool is the one arm that holds nothing: the hand is emptied, and the host's judge must see that.
void Hand() {
    const Arm arm = ArmOf();
    if (arm == Arm::ForgeTool) {
        const bool emptied = coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
        if (!emptied || coop::hand_item::LocalHandActor()) {
            Invalid("the hand was not emptied");
            return;
        }
        Go(Step::Forge);
        return;
    }
    const bool took = coop::dev::drill_hand::TakeIntoHandNow(L"shovel", L"prop_shovel_C");
    void* const hand = coop::hand_item::LocalHandActor();
    if (!took || !hand || R::ClassNameOf(hand) != L"prop_shovel_C") {
        Invalid("a shovel did not come into the hand");
        return;
    }
    if (arm == Arm::ForgeFar) {
        Go(Step::Forge);
    } else if (arm == Arm::ForgeGone) {
        MarkSwing();   // the host destroys a second pile on this word and names it
        Go(Step::Gone);
    } else {
        Go(Step::Aim);
    }
}

// forge_gone: the eid of the pile the host destroyed.
void Gone() {
    if (EndedByPeer()) {
        Go(Step::Done);
        return;
    }
    std::string text;
    if (PS::Peek(kSigGone, text) && !Words(text).empty()) {
        c.goneEid = static_cast<uint32_t>(std::strtoul(Words(text)[0].c_str(), nullptr, 10));
        Go(Step::Forge);
    } else if (Bound()) {
        Invalid("the host never named a pile it destroyed");
    }
}

// The ask forged: a raw ChipScrapAsk through the session's own send, which the script gate never saw. forge_gone names the
// destroyed pile's eid with the place of the live one, which stands in reach.
void Forge(coop::net::Session& s) {
    const Arm arm = ArmOf();
    // The host judges the tool: the shovel's announce must be queued ahead of the ask on the one ordered lane.
    if (arm != Arm::ForgeTool && !coop::hand_item::OwnAnnounced(L"prop_shovel_C")) {
        if (Bound()) Invalid("the shovel in the hand was never announced to the host");
        return;
    }
    MarkSwing();
    // The host takes its counts on the swing word and says so; an ask sent before that is judged against counts taken after
    // it (forge_gone waits on the destroyed pile's eid, which the host names after its counts).
    if (arm != Arm::ForgeGone) {
        std::string armed;
        if (!PS::Peek(kSigArmed, armed)) {
            if (EndedByPeer()) Go(Step::Done);
            else if (Bound()) Invalid("the host never took its counts for the forged ask");
            return;
        }
    }
    coop::net::ChipScrapAskPayload p{};
    p.elementId = arm == Arm::ForgeGone ? c.goneEid : c.eid;
    p.x = c.spot.X;
    p.y = c.spot.Y;
    p.z = c.spot.Z;
    c.sounds0 = RF::CountsNow().soundsMade;
    if (!s.SendReliableToSlot(0, coop::net::ReliableKind::ChipScrapAsk, &p, sizeof(p))) {
        Invalid("the forged ask was not sent");
        return;
    }
    UE_LOGI("[CHIPSCRAP] client: forged a ChipScrapAsk for eid=%u (arm %s)", p.elementId, Tag());
    Go(Step::Heard);
}

// The host's refusal is answered to this machine with the game's own use_deny cue, played as the routed sound; the host
// judges on the word that it was heard.
void Heard() {
    if (EndedByPeer()) {
        Go(Step::Done);
        return;
    }
    const uint64_t sounds = RF::CountsNow().soundsMade - c.sounds0;
    if (sounds < 1) {
        if (Bound()) Invalid("the refusal cue never reached this machine");
        return;
    }
    PS::Mark(kSigSettled, "0 0 0 " + std::to_string(sounds));
    UE_LOGI("[CHIPSCRAP] client: %llu refusal sound(s) played here", static_cast<unsigned long long>(sounds));
    Go(Step::Done);
}


// The camera turned until the player's own look trace names the pile: the shovel's dig traces the same ray.
void Aim(void* me) {
    void* const pile = c.pile.Get();
    ue_wrap::FVector at{};
    if (!pile || !E::TryGetActorLocation(pile, at)) {
        Invalid("the pile is gone before the swing");
        return;
    }
    at.Z += 10.f;
    const auto st = c.fan.Tick(me, at, E::ReadMainPlayerHitActor(me) == pile);
    if (st == D::AimFan::State::Failed) {
        void* const hit = E::ReadMainPlayerHitActor(me);
        char why[200];
        std::snprintf(why, sizeof(why), "the camera was fanned round the pile and the player's trace never named it (it names %ls)",
                      hit ? R::ClassNameOf(hit).c_str() : L"nothing");
        Invalid(why);
        return;
    }
    if (st == D::AimFan::State::Aimed) Go(Step::Swing);
}

// The shovel's own use, as the use key runs it: the hand item's playerHandUse_RMB, which plays the dig montage.
void Swing(void* me) {
    // The host judges the sender's hold: the shovel's announce is queued ahead of the ask on the one ordered lane once the
    // owner's tick has read the hand.
    if (!coop::hand_item::OwnAnnounced(L"prop_shovel_C")) {
        if (Bound()) Invalid("the shovel in the hand was never announced to the host");
        return;
    }
    void* const hand = coop::hand_item::LocalHandActor();
    void* const fn = hand ? R::FindDispatchFunctionCached(R::ClassOf(hand), L"playerHandUse_RMB") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<void*>(L"player", me)) {
        Invalid("the shovel's playerHandUse_RMB did not resolve");
        return;
    }
    c.before = TakeHood(c.spot);
    c.counts0 = CS::GetCounts();
    c.sounds0 = RF::CountsNow().soundsMade;
    PS::Mark(kSigSwing, std::to_string(c.eid));
    if (!ue_wrap::Call(hand, f)) {
        Invalid("the shovel's use was refused");
        return;
    }
    UE_LOGI("[CHIPSCRAP] client: swung at the pile eid=%u; round it %s", c.eid, HoodWords(c.before).c_str());
    Go(Step::Resolve);
}

// The swing ends in one of two events: an ask sent to the host (the scoop is the host's), or the pile gone from this
// copy with none (the scoop ran here alone). The host is told which, and the counts this copy has.
void Resolve() {
    if (EndedByPeer()) {
        Go(Step::Done);
        return;
    }
    const bool asked = CS::GetCounts().asked > c.counts0.asked;
    const bool gone = c.pile.Get() == nullptr;
    if (!asked && !gone) {
        if (Bound()) Invalid("the dig never reached the pile: no ask was sent and this copy was not scooped");
        return;
    }
    PS::Mark(kSigClient, std::string(asked ? "1 " : "0 ") + (gone ? "1 " : "0 ") + HoodText(TakeHood(c.spot)));
    UE_LOGI("[CHIPSCRAP] client: the swing ended -- asked=%d, this copy of the pile gone=%d", asked ? 1 : 0, gone ? 1 : 0);
    if (asked) Go(Step::WaitHost);
    else Go(Step::Done);   // the host judges the scoop that ran here alone
}

// The host's counts once its scoop showed, and then this copy's counts reaching them.
void WaitHost() {
    if (EndedByPeer()) {
        Go(Step::Done);
        return;
    }
    if (!c.haveHost) {
        std::string text;
        if (PS::Peek(kSigHost, text) && ParseHood(Words(text), 0, c.host)) {
            c.haveHost = true;
            UE_LOGI("[CHIPSCRAP] client: the host's scoop showed -- the host counts %s", HoodWords(c.host).c_str());
        } else if (Bound()) {
            Invalid("the host's scoop never showed");
        }
        return;
    }
    const Hood now = TakeHood(c.spot);
    if (now != c.host) {
        if (Bound()) {
            char why[200];
            std::snprintf(why, sizeof(why), "this copy never matched the host's counts: it counts %s, the host %s",
                          HoodWords(now).c_str(), HoodWords(c.host).c_str());
            Invalid(why);
        }
        return;
    }
    // The host's routed sound is its own message, sent at the end of the body, and may land after the props': the word
    // waits for it, and a verdict is never decided on a sound still on its way.
    const uint64_t sounds = RF::CountsNow().soundsMade - c.sounds0;
    if (sounds < 1) {
        if (Bound()) Invalid("the dig sound never reached this copy");
        return;
    }
    PS::Mark(kSigSettled, HoodText(now) + " " + std::to_string(sounds));
    UE_LOGI("[CHIPSCRAP] client: this copy counts what the host does (%s); %llu dig sound(s) played here",
            HoodWords(now).c_str(), static_cast<unsigned long long>(sounds));
    Go(Step::Done);
}

// The joiner: its join over and its load tail quiesced, the host's word names the place; this peer counts there.
void JoinWord() {
    std::string text;
    if (!PS::Peek(kSigWord, text)) {
        if (!Bound()) return;
        Decide(kJoinTag, kInvalid, "the host never told this joiner the place of its scoop");
        Go(Step::Done);
        return;
    }
    const auto w = Words(text);
    ue_wrap::FVector spot{};
    Hood host;
    if (w.size() < 6 || !ParseHood(w, 3, host)) {
        Decide(kJoinTag, kInvalid, "the host's word did not parse");
        Go(Step::Done);
        return;
    }
    spot.X = static_cast<float>(std::strtod(w[0].c_str(), nullptr));
    spot.Y = static_cast<float>(std::strtod(w[1].c_str(), nullptr));
    spot.Z = static_cast<float>(std::strtod(w[2].c_str(), nullptr));
    const Hood mine = TakeHood(spot);
    PS::Mark(kSigJoined, HoodText(mine));
    UE_LOGI("[CHIPSCRAP] joiner: counts %s round (%.0f,%.0f,%.0f); the host counts %s", HoodWords(mine).c_str(), spot.X, spot.Y,
            spot.Z, HoodWords(host).c_str());
    Go(Step::Done);
}

}  // namespace

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (ArmOf() == Arm::Joiner && c.step == Step::WaitReady) {
        if (!WorldUp(me)) return;
        if (!coop::join_membership_sweep::HasLoadTailQuiesced()) return;
        Go(Step::JoinWord);
    }
    switch (c.step) {
    case Step::WaitReady:
        if (!WorldUp(me)) return;
        Go(Step::Pick);
        return;
    case Step::Pick: if (me) Pick(me); return;
    case Step::Walk: Walk(); return;
    case Step::Hand: Hand(); return;
    case Step::Aim: if (me) Aim(me); return;
    case Step::Swing: if (me) Swing(me); return;
    case Step::Resolve: Resolve(); return;
    case Step::WaitHost: WaitHost(); return;
    case Step::JoinWord: JoinWord(); return;
    case Step::Gone: Gone(); return;
    case Step::Forge: Forge(s); return;
    case Step::Heard: Heard(); return;
    case Step::Done: return;
    }
}

void ClientOnDisconnect() {
    if (c.walk && c.walk->state.load() == 0) D::CancelBackgroundWalk(*c.walk);
    c.walk.reset();
    c.pile.Reset();
    c.step = Step::Done;
}

}  // namespace coop::dev::chipscrap_drill::detail
