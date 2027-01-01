// coop/props/prop_act_commit.cpp -- the host's half of a client's commit: the arrival of its commit word (OnCommit), the destroy or the
// family's apply it ends in, and the host-side unpack and conversion that run before a destroy. The request queue, the judge and the
// serve loop stay in coop/props/prop_act_host.cpp. Game thread.

#include "coop/props/prop_act_host.h"
#include "prop_act_host_detail.h"  // co-located private header: the slots, the tallies and the release OnCommit shares with the serve loop

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/slapper_target.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/host_spawn_watcher.h"
#include "coop/props/prop_act_destroyed.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_hold.h"
#include "coop/props/prop_sound.h"
#include "coop/props/remote_prop.h"
#include "coop/props/snack_act.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/actors/snack.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>

namespace coop::prop_act_host {
using namespace detail;
namespace {

namespace R  = ue_wrap::reflection;
using coop::net::PropActFamily;

// True when the contents were rolled. A roll that cannot run still lets the destroy proceed, so it is tallied. Each
// class (an MRE, a first aid kit) has its own `spawn`, which the thunk asks of the actor's class.
bool RollUnpack(void* actor, uint8_t slot, uint32_t eid) {
    g_rollingUnpack = true;
    // The births of this call are named exactly: the act drill's unpack steps say their contents from them.
    coop::host_spawn_watcher::CaptureBirths(true);
    const bool rolled = ue_wrap::prop_use::CallUnpackSpawn(actor);
    coop::host_spawn_watcher::CaptureBirths(false);
    g_rollingUnpack = false;
    if (!rolled) {
        ++g_tally[static_cast<int>(Tally::UnpackRollFailed)];
        UE_LOGW("prop_act: the %ls eid %u unpacked for slot %u could not roll its contents",
                R::ToString(R::NameOf(R::ClassOf(actor))).c_str(), static_cast<unsigned>(eid),
                static_cast<unsigned>(slot));
        return false;
    }
    ++g_unpacksRolled;
    return true;
}

// The conversion, on the host's copy, for `slot`'s granted use. True when the copy ended in it.
bool Convert(void* actor, uint8_t slot, uint32_t eid) {
    ue_wrap::CachedObjRef before;
    before.Set(actor);
    constexpr uint8_t kConvertAction = 4;   // the action the foods' and the bomb box's bodies switch on; it reads no player
    // The births of this call are named exactly: the act drill's convert steps say what the host made from them.
    coop::host_spawn_watcher::CaptureBirths(true);
    const bool ran = ue_wrap::prop_use::CallActionOptionIndex(actor, coop::players::Registry::Get().Local(), nullptr, {},
                                                             kConvertAction, nullptr);
    coop::host_spawn_watcher::CaptureBirths(false);
    if (!before.Is(actor)) {
        ++g_conversionsRun;
        return true;
    }
    ++g_tally[static_cast<int>(Tally::ConvertFailed)];
    UE_LOGW("prop_act: the %ls eid %u converted for slot %u did not end its copy (ran %d) -- destroyed instead",
            R::ToString(R::NameOf(R::ClassOf(actor))).c_str(), static_cast<unsigned>(eid), static_cast<unsigned>(slot),
            ran ? 1 : 0);
    return false;
}

void LogCommit(uint8_t slot, const coop::net::PropActCommitPayload& p, const char* outcome) {
    UE_LOGI("prop_act: commit slot %u id %u eid %u -> %s", static_cast<unsigned>(slot), static_cast<unsigned>(p.id),
            static_cast<unsigned>(p.eid), outcome);
}

// How far behind the newest ask a withdrawal may reach: more asks than a client sends within its own wait for an answer.
constexpr uint16_t kWithdrawReach = 256;

// A commit of 0 also takes an ask back: a client withdraws one it gave up (prop_act_replay.cpp). True when that is all there is
// to it: the ask leaves the queue, or it was sent and is neither queued nor reserved (it was answered while the withdrawal was on
// its way). A reserved one is the abort below, and an id the slot has not lately sent stays a bad commit. The ask will never run
// here, so its sender is told the state the target has, as after a refusal and at a refusal's pace; not where a newer ask of the
// target follows.
bool TakeBack(uint8_t slot, const coop::net::PropActCommitPayload& p) {
    Slot& sl = g_slots[slot];
    const Queued* const head = sl.queue.Front();
    const bool atHead = head && head->req.id == p.id;
    Queued gone;
    if (sl.queue.EraseFirst([&](const Queued& q) { return q.req.id == p.id && (gone = q, true); })) {
        if (atHead) {   // the head's waits end with it
            sl.headSinceMs = 0;
            sl.hostRunWaiting = false;
        }
        SayLeft(slot, gone, "withdrawn");
        if (p.flags != coop::net::kPropActWithdrawnForNewer &&
            sl.serve[coop::prop_act_families::kMaxFamilies].Take(kBudget, coop::net::NowMs())) {   // a token, as a served head pays
            const coop::prop_act_families::Family* const fam = coop::prop_act_families::Find(gone.req.family);
            void* const actor = fam ? coop::element::LiveActorOfType(gone.req.eid, fam->target)
                                    : coop::element::LivePropActor(gone.req.eid);
            if (actor) coop::prop_act_state::SendStateTo(slot, actor);
        }
    } else {
        // Ids wrap, so the distance behind the newest is by serial arithmetic; 0 is never sent.
        const bool sent = p.id != 0 && sl.askedAny && static_cast<uint16_t>(sl.newestAsk - p.id) < kWithdrawReach;
        if (!sent || coop::prop_hold::HoldsId(slot, p.id)) return false;
    }
    ++g_tally[static_cast<int>(Tally::Withdrawn)];   // no line for each: a client can send any number of them
    return true;
}

}  // namespace

void OnCommit(const coop::net::PropActCommitPayload& p, uint8_t senderSlot) {
    if (!IsHost()) return;
    UE_ASSERT_GAME_THREAD("prop_act_host::OnCommit");
    if (!InRoster(senderSlot)) return;
    const coop::slapper_target::DeedScope deed(senderSlot);  // what a slapper born of this commit hunts
    if (p.committed == 0 && TakeBack(senderSlot, p)) return;
    // No act re-judge here: MTA's NOTIFY_IN re-tests only that the reservation stands (CGame.cpp:3376-3383).
    void* actor = nullptr;
    const bool matched = coop::prop_hold::Match(senderSlot, p.id, p.eid, &actor);
    // A registered family is granted on the element type it names; the commit is routed by the grant's family, never to the
    // destroy.
    const coop::prop_act_families::Family* const fam = coop::prop_act_families::Find(g_slots[senderSlot].grantedFamily);
    const bool familyApply = fam && fam->apply == coop::prop_act_families::Apply::AtCommit;
    const bool liveAndSame = actor && actor == (fam ? coop::element::LiveActorOfType(p.eid, fam->target)
                                                     : coop::element::LivePropActor(p.eid));
    // A snack's own commit words are for a USE grant alone: the pocket and the hold of a snack keep the destroy path.
    const bool snackUse = liveAndSame && g_slots[senderSlot].grantedFamily == static_cast<uint8_t>(PropActFamily::Use) &&
                          ue_wrap::snack::IsSnack(actor);
    const internal::CommitStep step = internal::DecideCommit(matched, p.committed, liveAndSame, snackUse, p.flags, familyApply);
    ++g_slots[senderSlot].commits[static_cast<int>(step)];
    if (step == internal::CommitStep::BadCommit) {
        // An unmatched commit owns nothing; a matched one with a bad byte keeps its reservation for the real commit.
        ++g_tally[static_cast<int>(Tally::BadCommit)];
        g_refusals.Note(senderSlot, "bad commit", Now());
        return;
    }
    switch (step) {
    case internal::CommitStep::BadCommit:
        return;
    case internal::CommitStep::Abort:
        // A snack's use that aborted may have run the eater on the client's copy (an unreadable copy aborts): the host's
        // state is published so that copy is put back.
        if (snackUse) coop::snack_act::NoteAborted(actor);
        // A registered family's commit that aborted may have left the client's copy ahead of the host's: it is put back.
        if (familyApply && actor) fam->aborted(senderSlot, actor);
        ReleaseFor(senderSlot);
        LogCommit(senderSlot, p, internal::CommitName(step));
        return;
    case internal::CommitStep::TargetGone:
        ++g_tally[static_cast<int>(Tally::TargetGone)];
        ReleaseFor(senderSlot);
        LogCommit(senderSlot, p, internal::CommitName(step));
        return;
    case internal::CommitStep::SnackEnded:
    case internal::CommitStep::SnackApplied:
        // The reservation is released after the apply, which may end the host's copy; the apply never reads it.
        coop::snack_act::OnCommit(g_session, actor, p, senderSlot);
        ReleaseFor(senderSlot);
        LogCommit(senderSlot, p, internal::CommitName(step));
        return;
    case internal::CommitStep::FamilyApply: {
        // The apply reads the family's record of the judge, which the release then drops; a refused one puts the asker's copy back.
        const auto refused = fam->applyAtCommit(senderSlot, actor);
        if (refused) { ++g_tally[static_cast<int>(*refused)]; coop::prop_act_state::SendStateTo(senderSlot, actor); }
        ReleaseFor(senderSlot);
        LogCommit(senderSlot, p, refused ? "family-refused" : internal::CommitName(step));
        return;
    }
    case internal::CommitStep::Destroy:
        break;
    }
    // A conversion ends the host's copy itself, and the destroy seam sends that end to every peer; one that did not end
    // it is destroyed below, as the client's copy already is. The reservation goes first: the host's own watch on the
    // converting bodies refuses a call on a prop another slot holds.
    // The act drill's red arm: the conversion is skipped, so the drill's convert steps must fail.
    static const bool convertOff = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_convert_off);
    if (!convertOff && g_slots[senderSlot].grantedFamily == static_cast<uint8_t>(PropActFamily::Use) &&
        IsConvertible(actor)) {
        ReleaseFor(senderSlot);
        if (Convert(actor, senderSlot, p.eid)) {
            LogCommit(senderSlot, p, "converted");
            return;
        }
    }
    // The act drill's red arm: the open is skipped, so the drill's unpack steps must fail.
    static const bool unpackOff = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_mre_open_off);
    // The roll needs the live actor, so it runs before the destroy; the opening is heard after the destroy's result.
    ue_wrap::FVector unpackAt{};
    bool unpackRolled = false;
    if (!unpackOff && g_slots[senderSlot].grantedFamily == static_cast<uint8_t>(PropActFamily::Use) && IsUnpackable(actor))
        unpackRolled = RollUnpack(actor, senderSlot, p.eid) && ue_wrap::engine::TryGetActorLocation(actor, unpackAt);
    // The eid alone names the prop (no key), so the key fallback can never pick a sibling.
    ue_wrap::CachedObjRef before;
    before.Set(actor);
    coop::prop_act_destroyed::Note(senderSlot, p.eid, actor);   // a verb the client asks after the use names the prop gone
    coop::remote_prop::JudgedEnding ending;
    ending.payload.elementId = p.eid;
    ending.prop = before;
    // The sender is left out of the send: its own replay destroyed its copy.
    const bool destroyed = coop::remote_prop::EndJudged(*g_session, ending, senderSlot,
                                                    static_cast<PropActFamily>(g_slots[senderSlot].grantedFamily), senderSlot);
    if (internal::AfterDestroy(destroyed) == internal::AfterStep::FanOut) {
        if (unpackRolled) coop::prop_sound::PlayMreOpenAt(coop::players::Registry::Get().Local(), unpackAt);
    } else {
        ++g_tally[static_cast<int>(Tally::DestroyFailed)];
        UE_LOGE("prop_act: the host could not destroy eid %u for slot %u -- the client holds the item and the prop "
                "stands on every peer", static_cast<unsigned>(p.eid), static_cast<unsigned>(senderSlot));
    }
    ReleaseFor(senderSlot);
    LogCommit(senderSlot, p, destroyed ? "destroy" : "destroy-failed");
}

}  // namespace coop::prop_act_host
