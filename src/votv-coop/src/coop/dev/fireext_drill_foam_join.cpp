// coop/dev/fireext_drill_foam_join.cpp -- the spray_join arm of the fire extinguisher drill; see coop/dev/fireext_drill.h. The spray arm
// and what the foam arms share are in fireext_drill_foam.cpp.
//
// spray_join: before any client is launched (the rig's --client-after) the host sprays and sets an extinguisher (E) running away; once a
// joiner's world is up the host says "snapshot sent", and the joiner, whose lane delivers that line after the snapshot's messages,
// says whether it was told both and then whether it shows both (told and not shown is a FAIL at that read), and the end of the spray.
// A step waits on a state it reads, a chat line or a marker of fireext_sync; a time bound only says INVALID.

#include "fireext_drill_detail.h"

#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/props/fireext_sync.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/fire_extinguisher.h"
#include "ue_wrap/actors/int_objects.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <string>

namespace coop::dev::fireext_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace FX = ue_wrap::fire_extinguisher;
namespace DC = coop::dev::drill_chat;
namespace HB = coop::hand_item;
namespace FS = coop::fireext_sync;
namespace RV = coop::rig_verdict;

using foam::Active;
using foam::AtRest;
using foam::ClientMayStart;
using foam::EidOf;
using foam::Fact;
using foam::Firing;
using foam::Invalid;
using foam::IsExt;
using foam::Late;
using foam::Life;
using foam::LiveProp;
using foam::Local;
using foam::NumberAfter;
using foam::PressFire;
using foam::ReleaseFire;
using foam::SpawnTarget;
using foam::Stamp;
using foam::Verdict;
using foam::kExtCls;
using foam::kLocalBoundMs;
using foam::kPeerBoundMs;

constexpr const wchar_t* kExtPath = L"/Game/objects/prop_fireExt.prop_fireExt_C";
constexpr float kEntityCm = 160.f;   // the join arm's extinguisher before the host
constexpr float kDamage = 10.f;      // above the 5 that addDamage must exceed

const std::string kJSnap = "fxj snapshot sent ", kJSaw = "fxj saw", kJMiss = "fxj miss ", kJNoShow = "fxj noshow ",
                  kJEnded = "fxj ended ";

enum class JH { Start, WaitHand, WaitE, Damage, Press, Hold, Snapshot, WaitSaw, WaitEnded };
enum class JC { WaitLine, Decide, WaitShown, WaitEnd, Done };
JH g_jh = JH::Start;
JC g_jc = JC::WaitLine;
ue_wrap::CachedObjRef g_e;
bool g_prevReady[coop::net::kMaxPeers] = {};
bool g_heldSaid = false, g_damaged = false, g_pressed = false;
uint32_t g_sawSeq = 0;
uint32_t g_eidE = 0;   // the client: E's element id, as the host named it

void JHGo(JH s) {
    g_jh = s;
    Stamp();
}
void JCGo(JC s) {
    g_jc = s;
    Stamp();
}

// The host's hand and E stay full while the joiner loads, so a slow join does not drain what it is to be shown.
void KeepFull() {
    FX::WriteCharge(HB::LocalHandActor(), 1.f);
    if (void* const e = g_e.Get()) FX::WriteCharge(e, 1.f);
}

void JoinHost(coop::net::Session& s) {
    void* const me = Local();
    if (!me) return;
    void* const hand = HB::LocalHandActor();
    switch (g_jh) {
    case JH::Start:
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"fireExt", kExtCls)) return Invalid("the host's hand could not take an extinguisher");
        JHGo(JH::WaitHand);
        return;
    case JH::WaitHand:
        if (!IsExt(hand)) {
            Late(kLocalBoundMs, "the host's hand never held an extinguisher");
            return;
        }
        g_e.Set(SpawnTarget(me, kExtCls, kExtPath, kEntityCm));
        if (!g_e.Get()) return Invalid("the world refused the extinguisher E's spawn");
        JHGo(JH::WaitE);
        return;
    case JH::WaitE: {
        uint32_t eid = 0;
        if (!g_e.Get()) return Invalid("E died before it was damaged");
        if (AtRest(g_e, eid, true)) JHGo(JH::Damage);
        return;
    }
    case JH::Damage: {
        void* const e = g_e.Get();
        ue_wrap::FVector at{};
        if (!e || !E::TryGetActorLocation(e, at)) return Invalid("E's place could not be read before its damage");
        if (!g_damaged) {
            g_damaged = true;
            if (!ue_wrap::int_objects::InvokeAddDamage(e, nullptr, kDamage, at, ue_wrap::FVector{})) return Invalid("E's addDamage did not run");
        }
        if (Active(e) != 1) {
            Late(kLocalBoundMs, "the damage never started E's runaway");
            return;
        }
        KeepFull();
        Fact("E (eid %u) runs away; the host's hand charge and E's are held at 1", EidOf(e));
        JHGo(JH::Press);
        return;
    }
    case JH::Press:
        KeepFull();
        if (!g_pressed) {
            g_pressed = true;
            if (!PressFire(me)) return Invalid("the press through the input stub did not run");
        }
        if (Firing(hand) != 1) {
            Late(kLocalBoundMs, "the press never started the host's spray");
            return;
        }
        for (int i = 1; i < static_cast<int>(coop::net::kMaxPeers); ++i) g_prevReady[i] = s.IsSlotWorldReady(i);
        JHGo(JH::Hold);
        return;
    case JH::Hold: {
        KeepFull();
        if (!g_heldSaid) {
            g_heldSaid = true;
            Fact("SPRAY-JOIN HOLDING: the host sprays and E thrusts; the client may be launched");
        }
        if (Firing(hand) != 1) return Invalid("the host's spray ended before a joiner's world came up");
        for (int i = 1; i < static_cast<int>(coop::net::kMaxPeers); ++i) {
            const bool ready = s.IsSlotWorldReady(i);
            const bool edge = ready && !g_prevReady[i];
            g_prevReady[i] = ready;
            if (!edge) continue;
            Fact("slot %d's world is up: the join's replay has run", i);
            JHGo(JH::Snapshot);
            return;
        }
        return;
    }
    case JH::Snapshot:   // one tick after the edge: the replay, the snapshot included, runs at the edge
        KeepFull();
        DC::Say(kJSnap + std::to_string(EidOf(g_e.Get())));
        JHGo(JH::WaitSaw);
        return;
    case JH::WaitSaw: {
        KeepFull();
        std::string rest;
        if (DC::SeenHas(kJSaw)) {
            ReleaseFire(me);
            Fact("the joiner shows both: the host's stub is released");
            JHGo(JH::WaitEnded);
            return;
        }
        if (DC::SeenRestOf(kJNoShow, &rest)) {
            if (rest.size() >= 1 && rest[0] == '1') Verdict(RV::Outcome::Fail, "told the host's spray but its mirror did not show it");
            else Verdict(RV::Outcome::Fail, "told E's thrust but its copy did not show it");
            return;
        }
        if (!DC::SeenRestOf(kJMiss, &rest)) {
            Late(kPeerBoundMs, "the joiner's line never came");
            return;
        }
        void* const e = g_e.Get();
        const bool sprayMissed = rest.size() >= 1 && rest[0] == '1';
        const bool thrustMissed = rest.size() >= 3 && rest[2] == '1';
        const bool handOn = IsExt(hand) && Firing(hand) == 1;
        const bool eOn = e && Active(e) == 1 && Life(e) > 0.f;
        if (sprayMissed && handOn) Verdict(RV::Outcome::Fail, "the join snapshot did not carry the host's spray: the joiner was told none");
        else if (thrustMissed && eOn) Verdict(RV::Outcome::Fail, "the join snapshot did not carry E's thrust: the joiner was told none");
        else Invalid("what the joiner missed had already ended on the host");
        return;
    }
    case JH::WaitEnded: {
        std::string rest;
        if (!DC::SeenRestOf(kJEnded, &rest)) {
            Late(kPeerBoundMs, "the joiner's spray-ended line never came");
            return;
        }
        if (rest == "0")
            Verdict(RV::Outcome::Pass, "a joiner was told the host's spray and a runaway extinguisher that began before it "
                    "joined, showed both, and showed the spray end");
        else
            Verdict(RV::Outcome::Fail, "the joiner's mirror of the host's hand still sprayed after the host's release");
        return;
    }
    }
}

void JoinClient() {
    if (!Local() || !ClientMayStart()) return;
    switch (g_jc) {
    case JC::WaitLine: {
        double eid = 0.0;
        if (!NumberAfter(kJSnap, eid)) {
            Late(kPeerBoundMs, "the host's snapshot-sent line never came");
            return;
        }
        g_eidE = static_cast<uint32_t>(eid);
        Fact("the host says its snapshot is sent (E is eid %u)", g_eidE);
        JCGo(JC::Decide);
        return;
    }
    case JC::Decide: {
        // The snapshot's messages reached this peer before the line (one lane): each state was told or it never will be.
        const bool sprayTold = FS::SprayToldOn(0) || FS::LastSprayApplied(0).seq != 0;
        const bool thrustTold = FS::ThrustWaits(g_eidE) || FS::LastThrustApplied(g_eidE).seq != 0;
        if (!sprayTold || !thrustTold) {
            Fact("the snapshot told this joiner: spray=%d thrust=%d", sprayTold ? 1 : 0, thrustTold ? 1 : 0);
            DC::Say(kJMiss + (sprayTold ? "0 " : "1 ") + (thrustTold ? "0" : "1"));
            JCGo(JC::Done);
            return;
        }
        JCGo(JC::WaitShown);
        return;
    }
    case JC::WaitShown: {
        void* const mirror = HB::MirrorActorForSlot(0);
        const FS::Applied spray = FS::LastSprayApplied(0);
        const FS::Applied thrust = FS::LastThrustApplied(g_eidE);
        void* const copy = LiveProp(g_eidE);
        // A marker is written after its actor: a marker on over an actor that reads off is a display that failed, decided now.
        const bool sprayNotShown = spray.on && IsExt(mirror) && Firing(mirror) == 0;
        const bool thrustNotShown = thrust.on && IsExt(copy) && Active(copy) == 0;
        if (sprayNotShown || thrustNotShown) {
            Fact("told but not shown: spray=%d thrust=%d", sprayNotShown ? 1 : 0, thrustNotShown ? 1 : 0);
            DC::Say(kJNoShow + (sprayNotShown ? "1 " : "0 ") + (thrustNotShown ? "1" : "0"));
            JCGo(JC::Done);
            return;
        }
        if (!(spray.on && IsExt(mirror) && Firing(mirror) == 1 && thrust.on && IsExt(copy) && Active(copy) == 1)) {
            Late(kPeerBoundMs, "the spray or the thrust the snapshot told never reached its actor");
            return;
        }
        g_sawSeq = spray.seq;
        Fact("this joiner shows the host's spray (mirror firing=1) and E's thrust (active=1)");
        DC::Say(kJSaw);
        JCGo(JC::WaitEnd);
        return;
    }
    case JC::WaitEnd: {
        const FS::Applied a = FS::LastSprayApplied(0);
        if (a.seq == g_sawSeq || a.on) {
            Late(kPeerBoundMs, "the host's spray end never reached this joiner");
            return;
        }
        void* const mirror = HB::MirrorActorForSlot(0);
        const int firing = IsExt(mirror) ? Firing(mirror) : -1;
        Fact("the host's spray end reached this joiner: its mirror reads firing=%d. SPRAY-JOIN DONE", firing);
        DC::Say(kJEnded + (firing == 0 ? "0" : "1"));
        JCGo(JC::Done);
        return;
    }
    case JC::Done:
        return;
    }
}

}  // namespace

void FoamJoinHost(coop::net::Session& s) { JoinHost(s); }
void FoamJoinClient() { JoinClient(); }

void FoamJoinReset() {
    g_jh = JH::Start;
    g_jc = JC::WaitLine;
    g_e.Reset();
    g_heldSaid = g_damaged = g_pressed = false;
    g_sawSeq = 0;
    g_eidE = 0;
    for (bool& r : g_prevReady) r = false;
}

}  // namespace coop::dev::fireext_drill::detail
