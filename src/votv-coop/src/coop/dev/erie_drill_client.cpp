// coop/dev/erie_drill_client.cpp -- the client's steps of the Erie drill: it waits for the host's Erie to stand here as a
// mirror (and the hold's copy to be gone), judges the mirror arm there, walks by the director to its copy and acts on
// it through the copy's own body, as a player's use, hit, cut and pick-up reach it. See coop/dev/erie_drill.h.

#include "erie_drill_detail.h"

#include "coop/creatures/erie_sync.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <memory>
#include <vector>

namespace coop::dev::erie_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace ES = coop::erie_sync;
namespace R  = ue_wrap::reflection;

namespace {

enum class CSt { WaitReady, WaitWords, WaitMirror, Walk, Act, Finished };
CSt g_c = CSt::WaitReady;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_eid = 0, g_farEid = 0;
uint64_t g_stepAt = 0;

void Go(CSt s) {
    g_c = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs = kBoundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void* Mirror() { return EL::LiveActorOfType(static_cast<EL::ElementId>(g_eid), EL::ElementType::WorldActor); }

// A hold copy still standing within 500 cm of `at`: its begin play has not run its course here yet.
bool HoldNear(const ue_wrap::FVector& at) {
    void* found[16];
    const int n = ue_wrap::world_instances::Find(L"prop_erieHold_C", found, 16);
    for (int i = 0; i < n; ++i) {
        ue_wrap::FVector q{};
        if (E::TryGetActorLocation(found[i], q) && (q.X - at.X) * (q.X - at.X) + (q.Y - at.Y) * (q.Y - at.Y) < 500.f * 500.f) return true;
    }
    return false;
}

// One of the copy's own bodies, called with the parameters the player's input gives it: the use with the player and
// what its hand holds, the pick-up with the player and action 7, the hit with the player as its actor, the cut unclean.
enum class Body { Use, PickUp, Hit, Cut };
bool CallOn(void* obj, Body body, void* me) {
    const wchar_t* const fn = body == Body::Use ? L"playerUsedOn" : body == Body::PickUp ? L"actionOptionIndex"
                            : body == Body::Hit ? L"addDamage" : L"slice";
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(obj), fn));
    if (!pf.valid()) return false;
    switch (body) {
    case Body::Use:
        pf.Set<void*>(L"player", me);
        pf.Set<void*>(L"holdObject", coop::hand_carry::LocalHeld());
        break;
    case Body::PickUp:
        pf.Set<void*>(L"player", me);
        pf.Set<uint8_t>(L"action", 7);
        break;
    case Body::Hit:
        pf.Set<void*>(L"actor", me);
        pf.Set<float>(L"damage", 10.f);
        break;
    case Body::Cut:
        pf.Set<bool>(L"clean", false);
        break;
    }
    return ue_wrap::Call(obj, pf);
}

// The mirror arm's second half: the copy's own fireDamage past its life, the burn that on every machine running it mints a
// trash clump and ends that machine's Erie. Refused on a client, the copy stands; a copy that ended ran it here.
void Burn(void* copy) {
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(copy), L"fireDamage"));
    if (!pf.valid()) return Invalid("the copy has no fireDamage");
    pf.Set<float>(L"damage", 100000.f);
    if (!ue_wrap::Call(copy, pf)) return Invalid("the copy's fireDamage did not run");
    const bool stands = Mirror() != nullptr;
    Fact("the copy's fireDamage past its life ran; the copy %s", stands ? "stands" : "ended");
    if (!stands) return Fail("this client's copy of the host's Erie burned out on its own");
    Pass("the client holds the host's Erie as a mirror, none of its own, and its copy runs none of the Erie's own bodies");
}

// The forged arm: an Erie no element names, the far Erie, and an op the wire has no place for.
void Forge(coop::net::Session& s) {
    const bool a = ES::SendAsk(ES::EncodeAsk(ES::kHit, 900001, g_eid + kForgedEidOffset, false, nullptr));
    const bool b = ES::SendAsk(ES::EncodeAsk(ES::kHit, 900002, g_farEid, false, nullptr));
    std::vector<uint8_t> bad = ES::EncodeAsk(ES::kHit, 900003, g_eid, false, nullptr);
    bad[0] = 9;
    const bool c = ES::SendAsk(bad);
    if (!a || !b || !c) return Invalid("a forged ask was not sent");
    DM::Send(s, DM::Tag::kErie, kActed);
    Fact("sent a hit of no Erie, a hit of the far Erie and a malformed ask, and told the host");
    Go(CSt::Finished);
}

void Act(coop::net::Session& s, void* me) {
    void* const copy = Mirror();
    if (!copy) return Invalid("the host's Erie left this client's world before the act");
    bool ran = false;
    switch (CurrentArm()) {
    case Arm::Feed:
    case Arm::Join:
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"cheese", L"prop_food_cheese_C")) return Invalid("a cheese did not come into the hand");
        ran = CallOn(copy, Body::Use, me);
        break;
    case Arm::Hit: ran = CallOn(copy, Body::Hit, me); break;
    case Arm::Cut: ran = CallOn(copy, Body::Cut, me); break;
    case Arm::PickUp: {
        ran = CallOn(copy, Body::PickUp, me);
        if (!ran) return Invalid("the pick-up did not run on the copy");
        if (Mirror()) Pass("the client's pick-up was cancelled and its copy of the host's Erie stays");
        else Fail("the client's pick-up dragged its copy of the host's Erie off");
        return;
    }
    default: return;
    }
    if (!ran) return Invalid("the act did not run on the copy");
    DM::Send(s, DM::Tag::kErie, kActed);
    Fact("acted on the copy of Erie eid %u and told the host", g_eid);
    Go(CSt::Finished);
}

}  // namespace

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    if (coop::players::Registry::Get().LocalPeerId() != ActingSlot()) return;
    switch (g_c) {
    case CSt::WaitReady:
        if (!MayStart()) return;
        Fact("in the host's world");
        Go(CSt::WaitWords);
        return;
    case CSt::WaitWords: {
        const uint32_t want = CurrentArm() == Arm::Forged ? 2u : 1u;
        if (MarkersSince() < want) {
            Late("the host never named its Erie", kBoundMs * 2);
            return;
        }
        if (!(MarkerToken(0) & kData) || (want == 2 && !(MarkerToken(1) & kData))) return Invalid("the host's word names no Erie");
        g_eid = MarkerToken(0) & ~kData;
        g_farEid = want == 2 ? MarkerToken(1) & ~kData : 0;
        Go(CSt::WaitMirror);
        return;
    }
    case CSt::WaitMirror: {
        void* const copy = Mirror();
        ue_wrap::FVector at{};
        if (!copy || !E::TryGetActorLocation(copy, at) || HoldNear(at)) {
            Late("the host's Erie never stood here as a mirror");
            return;
        }
        if (CurrentArm() == Arm::Mirror || CurrentArm() == Arm::Join) {
            const float p[3] = {at.X, at.Y, at.Z};
            const ErieCount n = CountEries(p, kNearCm);
            Fact("the host's Erie eid %u stands here; living Eries near it: %d, %d of them no element names", g_eid, n.all, n.unnamed);
            if (n.unnamed > 0) return Fail("this client minted %d Erie of its own beside the host's", n.unnamed);
            if (CurrentArm() == Arm::Mirror) return Burn(copy);
        }
        if (CurrentArm() == Arm::Forged) return Forge(s);
        g_walk = coop::director::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS);
        if (!g_walk) return Invalid("the walk to the Erie did not start");
        Fact("walking to the copy of Erie eid %u by the director", g_eid);
        Go(CSt::Walk);
        return;
    }
    case CSt::Walk:
        if (g_walk && g_walk->state.load() == 1) {
            Fact("the walk reached the Erie");
            Go(CSt::Act);
            return;
        }
        if (g_walk && g_walk->state.load() == 2) return Invalid("the walk to the Erie did not arrive");
        Late("the walk to the Erie never ended", static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000);
        return;
    case CSt::Act:
        return Act(s, me);
    case CSt::Finished:
        return;
    }
}

void ClientOnDisconnect() {
    g_c = CSt::WaitReady;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_eid = g_farEid = 0;
}

}  // namespace coop::dev::erie_drill::detail
