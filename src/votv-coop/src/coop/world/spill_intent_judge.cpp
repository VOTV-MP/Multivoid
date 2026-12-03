// coop/world/spill_intent_judge.cpp -- see coop/world/spill_intent_judge.h.

#include "coop/world/spill_intent_judge.h"
#include "coop/world/spill_decal_class.h"
#include "coop/world/spill_mark_bound.h"

#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/slot_count.h"

#include "ue_wrap/actors/grime_spill.h"

#include <cstdint>
#include <cwchar>

namespace coop::spill_sync {
namespace {

namespace GS = ue_wrap::grime_spill;

// A client's marks: a bleeding body drops one at most every 0.25 s (4 a second, effect_bloodLoss_C's timer clamp) and a
// step's splat comes once a stride, so 8 a second is twice the fastest of either, with room for a drop that lands as a mark
// and its drip; the burst holds the drill's five drops at once, with slack.
constexpr coop::net::IntentBudget kMarkBudget{12.0f, 8.0f};
// A client's spills and wipes: a pour is one decal per pour tick from the one bottle a hand holds (the drill's whole beer
// left 7 and 8 decals, its wine 10, so a burst of 16 holds a bottle's whole pour even landed at once), and a wipe is one
// decal per ask, which the grime lane's own queue refills at 16 a second (docs/devices.md), so no granted wipe runs faster.
constexpr coop::net::IntentBudget kSpillBudget{16.0f, 16.0f};

coop::net::IntentBucket g_marks[coop::players::kMaxPeers];
coop::net::IntentBucket g_spills[coop::players::kMaxPeers];

}  // namespace

Kind KindOf(const std::wstring& cls) {
    if (_wcsnicmp(cls.c_str(), L"grime_poo", 9) == 0) return Kind::Poo;
    return _wcsnicmp(cls.c_str(), L"grime_blood", 11) == 0 ? Kind::Blood : Kind::Other;
}

void ResetIntentBudgets() {
    for (auto& b : g_marks) b.Reset();
    for (auto& b : g_spills) b.Reset();
}

void ResetIntentBudgetOf(int slot) {
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    g_marks[slot].Reset();
    g_spills[slot].Reset();
}

IntentRuling JudgeIntent(int slot, const coop::net::SpillPayload& p, const std::wstring& cls, const ue_wrap::FVector& by) {
    IntentRuling r;
    const float dx = p.loc[0] - by.X, dy = p.loc[1] - by.Y, dz = p.loc[2] - by.Z;
    r.inReach = dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm;
    if (!IsLaneClass(cls)) {   // the table is an allow-list for what a client names, a wipe too
        r.refusal = "an intent naming a decal class outside the lane's table";
        return r;
    }
    // Every kind of intent spends its slot's token before anything is searched, loaded or made, so a flood of refused
    // intents costs the host no more than a flood of good ones.
    r.wipe = p.process == kGone;
    r.kind = r.wipe ? Kind::Other : KindOf(cls);
    const bool mark = r.kind != Kind::Other;
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers) ||
        !(mark ? g_marks : g_spills)[slot].Take(mark ? kMarkBudget : kSpillBudget, coop::net::NowMs())) {
        r.refusal = mark ? "a mark intent past the slot's budget" : "a spill or wipe intent past the slot's budget";
        return r;
    }
    if (!r.inReach) {
        r.refusal = r.wipe ? "a wipe intent out of the slot's reach" : "an intent out of the slot's reach";
        return r;
    }
    if (r.wipe) return r;   // the client wiped the host's spill away: the host's goes, and its end says so
    if (r.kind == Kind::Poo && !PooNear({p.loc[0], p.loc[1], p.loc[2]})) {   // a poo's splat needs a poo
        r.refusal = "a poo splat intent with no poo near it on the host";
        return r;
    }
    if (!GS::IsDecalClass(DecalClassOf(cls)))
        r.refusal = "an intent whose decal class is not loaded here and its table row did not load it";
    return r;
}

}  // namespace coop::spill_sync
