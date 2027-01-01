// coop/props/prop_act_judge.cpp -- see coop/props/prop_act_judge.h.

#include "coop/props/prop_act_judge.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/element/player.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_hold.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/prop.h"

#include <cwchar>
#include <string>

namespace coop::prop_act_judge {
namespace {

namespace EL = coop::element;
namespace PF = coop::prop_act_families;

// A bucket per registered family and slot, by the family's place in the table (an id is a wire byte and bounds nothing).
coop::net::IntentBucket g_buckets[PF::kMaxFamilies][coop::net::kMaxPeers];

// The state families' drill reds (config_registry_rows_dev_prop_act_verb.inc), each read once: the reach step skipped, and the
// reservation check skipped, so a second ask of a reserved target is granted too.
bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_reach_off);
    return s;
}
bool GrantTwice() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_grant_twice);
    return s;
}
// The TV remote's red (config_registry_rows_dev_switch.inc): a held remote is judged with the reach, as any press.
bool RemoteReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_remote_reach_off);
    return s;
}

// The TV remote's second red: a held remote that is linked at all is taken for a press on any prop of a remote's family.
bool RemoteKeyOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_remote_key_off);
    return s;
}

// Whether the slot's held TV remote is linked to `actor`. The link is the remote's own `objectKey`, written by its left click
// while it is held and carried at names[1][0] of its save record (prop_tvremote_C getData, loadData). The host asks for a remote
// in the slot's hand and a link that names this very prop: the game's own remote presses its one linked prop, from anywhere.
bool RemoteLinkedTo(uint8_t slot, void* actor) {
    constexpr const wchar_t* kRemoteClass = L"prop_tvremote_C";
    if (!coop::hand_item::HeldClassIs(slot, kRemoteClass)) return false;
    const auto* const rec = coop::hand_record_sync::StoredRecord(slot);
    if (!rec || ::_wcsicmp(rec->className.c_str(), kRemoteClass) != 0 || rec->names.size() < 2 || rec->names[1].empty())
        return false;
    const std::wstring& link = rec->names[1][0];
    return !link.empty() && link != L"None" &&
           (RemoteKeyOff() || ::_wcsicmp(link.c_str(), ue_wrap::prop::GetInteractableKeyString(actor).c_str()) == 0);
}

// The live actor an element id names for a family's target type. A player's element holds no actor of its own (players::Registry
// binds its puppet): a Player target is its puppet's body, which a family whose verb is the asker's own (coop/props/prop_act_self)
// names.
void* TargetActor(uint32_t eid, EL::ElementType type) {
    if (type != EL::ElementType::Player) return EL::LiveActorOfType(eid, type);
    EL::Element* const e = EL::Registry::Get().Get(static_cast<EL::ElementId>(eid));
    if (!e || e->GetType() != EL::ElementType::Player) return nullptr;
    coop::RemotePlayer* const rp = static_cast<EL::Player*>(e)->Puppet();
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

}  // namespace

bool ReadTarget(coop::net::Session& session, uint8_t slot, const coop::net::PropActRequestPayload& req,
                coop::prop_act_host::internal::ActInputs& in, void*& actor, float& dist, float& allowed) {
    const PF::Family* const fam = PF::Find(req.family);
    const auto tok = EL::IntentTarget::ForClientIntent(session, slot, fam && fam->reachUU > 0.0f ? fam->reachUU : kActReachUU);
    in.hasBody = tok.HasBody();
    if (!in.hasBody) return false;
    actor = fam ? TargetActor(req.eid, fam->target) : EL::LivePropActor(req.eid);
    in.live = actor != nullptr;
    if (!in.live) return false;
    in.classOk = !fam || PF::InStateClasses(*fam, actor);
    if (!in.classOk) return false;
    // A family that ignores reservations (a crank beside a pour) is judged beside another slot's reservation, and one that ignores
    // holds (a switch's toggle) beside a drive, a hook or the host's own grab.
    if (!GrantTwice()) {
        const coop::prop_hold::Holder who = coop::prop_hold::WhoHolds(actor, slot);
        const bool ignored = who == coop::prop_hold::Holder::None ||
                             (who == coop::prop_hold::Holder::Reservation ? fam && fam->ignoresReservation : fam && fam->ignoresHold);
        in.heldByOther = !ignored;
    }
    if (in.heldByOther) return false;
    ue_wrap::FVector place{};
    const EL::IntentSubject sub = fam && fam->reachPoint && fam->reachPoint(req.verb, place)
                                      ? tok.AuthorizeSegment(place, place) : tok.Authorize(actor);
    in.reach = sub.outcome;
    dist = sub.distUU;
    allowed = sub.reachUU;
    if (in.reach == EL::IntentOutcome::OutOfReach && ReachOff()) in.reach = EL::IntentOutcome::Ok;
    // A remote's press reaches the prop it is linked to from anywhere.
    if (in.reach == EL::IntentOutcome::OutOfReach && fam && fam->remoteReach && !RemoteReachOff() && RemoteLinkedTo(slot, actor))
        in.reach = EL::IntentOutcome::Ok;
    return in.reach == EL::IntentOutcome::Ok;
}

bool InReach(coop::net::Session& session, uint8_t slot, void* actor) {
    const auto tok = EL::IntentTarget::ForClientIntent(session, slot, kActReachUU);
    return tok.HasBody() && tok.Authorize(actor).outcome == EL::IntentOutcome::Ok;
}

bool TakeBudget(uint8_t family, uint8_t slot) {
    const size_t i = PF::IndexOf(family);
    if (i >= PF::kMaxFamilies || slot >= coop::net::kMaxPeers) return false;
    const coop::net::IntentBudget& budget = PF::Find(family)->budget;
    if (budget.burst == 0.0f && budget.perSecond == 0.0f) return true;   // a family with no budget charges nothing, by contract
    return g_buckets[i][slot].Take(budget, coop::net::NowMs());
}

void ResetBudgetsOf(uint8_t slot) {
    if (slot >= coop::net::kMaxPeers) return;
    for (auto& family : g_buckets) family[slot].Reset();
}

void ResetBudgets() {
    for (auto& family : g_buckets)
        for (coop::net::IntentBucket& b : family) b.Reset();
}

}  // namespace coop::prop_act_judge
