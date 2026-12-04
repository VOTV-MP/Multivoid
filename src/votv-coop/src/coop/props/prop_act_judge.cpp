// coop/props/prop_act_judge.cpp -- see coop/props/prop_act_judge.h.

#include "coop/props/prop_act_judge.h"

#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_hold.h"

namespace coop::prop_act_judge {
namespace {

namespace EL = coop::element;
namespace PF = coop::prop_act_families;

// A bucket per registered family and slot, by the family's place in the table (an id is a wire byte and bounds nothing).
coop::net::IntentBucket g_buckets[PF::kMaxFamilies][coop::net::kMaxPeers];

}  // namespace

bool ReadTarget(coop::net::Session& session, uint8_t slot, const coop::net::PropActRequestPayload& req,
                coop::prop_act_host::internal::ActInputs& in, void*& actor, float& dist, float& allowed) {
    const auto tok = EL::IntentTarget::ForClientIntent(session, slot, kActReachUU);
    in.hasBody = tok.HasBody();
    if (!in.hasBody) return false;
    const PF::Family* const fam = PF::Find(req.family);
    actor = fam ? EL::LiveActorOfType(req.eid, fam->target) : EL::LivePropActor(req.eid);
    in.live = actor != nullptr;
    if (!in.live) return false;
    in.heldByOther = coop::prop_hold::HeldByOther(actor, slot);
    if (in.heldByOther) return false;
    const EL::IntentSubject sub = tok.Authorize(actor);
    in.reach = sub.outcome;
    dist = sub.distUU;
    allowed = sub.reachUU;
    return in.reach == EL::IntentOutcome::Ok;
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
