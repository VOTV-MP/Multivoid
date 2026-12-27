// coop/props/prop_act_decide.cpp -- the prop act lane's pure decisions (coop/props/prop_act_host.h, namespace internal).

#include "coop/props/prop_act_host.h"

#include "coop/net/protocol.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/snack_act.h"

#include <cstdint>
#include <optional>

namespace coop::prop_act_host {

using coop::net::PropActFamily;

namespace internal {

ActVerdict Decide(const ActInputs& in) {
    if (!in.worldReady) return ActVerdict::Wait;
    if (in.holdsReservation) return ActVerdict::Wait;
    if (in.askerDead) return ActVerdict::Dead;
    if (!in.hasBody) return ActVerdict::Wait;
    if (!in.live) return ActVerdict::Gone;
    if (!in.classOk) return ActVerdict::WrongFamily;
    if (in.heldByOther) return ActVerdict::Held;
    // Authorize answers NoBody for the state HasBody reads, so this is the defence for a body lost between the two.
    if (in.reach == coop::element::IntentOutcome::NoBody) return ActVerdict::Wait;
    if (in.reach != coop::element::IntentOutcome::Ok) return ActVerdict::Reach;
    if (!in.familyFits) return ActVerdict::WrongFamily;
    if (in.contentsOwed) return ActVerdict::Wait;
    return ActVerdict::Grant;
}

bool KnownFamily(uint8_t family) {
    if (IsPropFamily(family)) return true;
    const auto* const fam = coop::prop_act_families::Find(family);
    return fam && fam->apply != coop::prop_act_families::Apply::None;   // a state-only family has no verb to ask
}

bool IsPropFamily(uint8_t family) {
    return family >= static_cast<uint8_t>(PropActFamily::Pocket) && family <= static_cast<uint8_t>(PropActFamily::Hold);
}

bool PocketFits(const ActTraits& t) {
    return t.read && !t.collectRefused && !t.child && (t.frozen || t.simulating || t.driven) && t.canCollect &&
           !t.heavy && t.meshRoot && t.volumeFits && t.saveClass;
}

bool HoldFits(const ActTraits& t) {
    return t.read && !t.pickupRefused &&
           (t.frozen || ((t.simulating || t.driven) && !t.child && !t.heavy && t.canHold)) && !t.ignoreSave &&
           t.saveClass && t.equipRow;
}

bool UseFits(const ActTraits& t) { return t.read && t.offered && !(t.foodBody && t.notEdible); }

std::optional<Tally> FirstRefusal(uint8_t family, const ActTraits& t) {
    if (!IsPropFamily(family)) return Tally::FitBadFamily;
    if (!t.read) return Tally::FitUnread;
    if (family == static_cast<uint8_t>(PropActFamily::Pocket)) {
        if (t.collectRefused) return Tally::FitCollectRefused;
        if (t.child) return Tally::FitChild;
        if (!(t.frozen || t.simulating || t.driven)) return Tally::FitPhysics;
        if (!t.canCollect) return Tally::FitCanCollect;
        if (t.heavy) return Tally::FitHeavy;
        if (!t.meshRoot) return Tally::FitMeshRoot;
        if (!t.volumeFits) return Tally::FitVolume;
        if (!t.saveClass) return Tally::FitSaveClass;
    } else if (family == static_cast<uint8_t>(PropActFamily::Hold)) {
        if (t.pickupRefused) return Tally::FitPickupRefused;
        if (!t.frozen) {
            if (!(t.simulating || t.driven)) return Tally::FitPhysics;
            if (t.child) return Tally::FitChild;
            if (t.heavy) return Tally::FitHeavy;
            if (!t.canHold) return Tally::FitCanHold;
        }
        if (t.ignoreSave) return Tally::FitIgnoreSave;
        if (!t.saveClass) return Tally::FitSaveClass;
        if (!t.equipRow) return Tally::FitEquipRow;
    } else {
        if (!t.offered) return Tally::FitNoUseRow;
        if (t.foodBody && t.notEdible) return Tally::FitNotEdible;
    }
    return std::nullopt;
}

std::optional<coop::net::PropActReplyPayload> ReplyFor(ActVerdict v, uint16_t id) {
    switch (v) {
    case ActVerdict::Grant:       return coop::net::PropActReplyPayload{id, 1, 0};
    case ActVerdict::Gone:        return coop::net::PropActReplyPayload{id, 0, 1};
    case ActVerdict::WrongFamily: return coop::net::PropActReplyPayload{id, 0, 2};
    case ActVerdict::Held:        return coop::net::PropActReplyPayload{id, 0, 3};
    case ActVerdict::Reach:       return coop::net::PropActReplyPayload{id, 0, 4};
    case ActVerdict::Dead:        return coop::net::PropActReplyPayload{id, 0, 6};
    case ActVerdict::Wait:        break;
    }
    return std::nullopt;
}

CommitStep DecideCommit(bool matched, uint8_t committed, bool liveAndSame, bool snack, uint8_t flags, bool familyApply) {
    if (!matched) return CommitStep::BadCommit;
    if (committed == 0) return CommitStep::Abort;
    if (committed != 1 && committed != coop::snack_act::kCommitApplied) return CommitStep::BadCommit;
    if (!liveAndSame) return CommitStep::TargetGone;
    // A registered family's target stays: its commit of 1 is its result written on the host, never the destroy.
    if (familyApply) return committed == 1 && flags == 0 ? CommitStep::FamilyApply : CommitStep::BadCommit;
    // The flags are a snack's: a commit of the prop's other families carries none and never a 2.
    if (!snack) return committed == 1 && flags == 0 ? CommitStep::Destroy : CommitStep::BadCommit;
    if (!coop::snack_act::internal::WellFormedSnackCommit(committed, flags)) return CommitStep::BadCommit;
    return committed == 1 ? CommitStep::SnackEnded : CommitStep::SnackApplied;
}

AfterStep AfterDestroy(bool destroyed) { return destroyed ? AfterStep::FanOut : AfterStep::DestroyFailed; }

const char* VerdictName(ActVerdict v) {
    switch (v) {
    case ActVerdict::Wait:        return "wait";
    case ActVerdict::Gone:        return "gone";
    case ActVerdict::WrongFamily: return "wrong-family";
    case ActVerdict::Held:        return "held";
    case ActVerdict::Reach:       return "reach";
    case ActVerdict::Grant:       return "grant";
    case ActVerdict::Dead:        return "dead";
    }
    return "";
}

const char* CommitName(CommitStep s) {
    switch (s) {
    case CommitStep::BadCommit:  return "bad";
    case CommitStep::Abort:      return "abort";
    case CommitStep::TargetGone: return "target-gone";
    case CommitStep::Destroy:    return "destroy";
    case CommitStep::SnackEnded:   return "snack-ended";
    case CommitStep::SnackApplied: return "snack-applied";
    case CommitStep::FamilyApply:  return "family-apply";
    }
    return "";
}

}  // namespace internal

}  // namespace coop::prop_act_host
