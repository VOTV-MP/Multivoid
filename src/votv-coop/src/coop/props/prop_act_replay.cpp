// coop/props/prop_act_replay.cpp -- the host's answer to a client's ask, and the granted replay under its latch; see
// coop/props/prop_act_request.h.
//
// A refusal shows a line and closes the record; a grant replays the game's verb on the client's copy under the latch the
// destroy seam asks, and sends the commit. A commit the transport refused is kept and sent again, and a request whose wait
// ran out is kept until the host answers it. The ask and the pending record are prop_act_ask.cpp's.

#include "coop/props/prop_act_request.h"
#include "prop_act_request_detail.h"

#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_hold.h"
#include "coop/props/prop_sound.h"
#include "coop/props/remote_prop.h"
#include "coop/props/snack_act.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <iterator>
#include <vector>

namespace coop::prop_act_request {
namespace {

namespace E  = ue_wrap::engine;
namespace PU = ue_wrap::prop_use;
using detail::Close;
Pending& g_rec = detail::Record();   // the ask's pending record
namespace sg = ue_wrap::script_gate;
using coop::net::ReliableKind;
using coop::prop_act_lines::ShowBadReason;
using coop::prop_act_lines::ShowBusy;
using coop::prop_act_lines::ShowNotAsked;
using coop::prop_act_lines::ShowRefusal;

// A reply that has not come in this long closes the record: an honest wait ends in milliseconds, so the bound covers
// only a transport that refused the reply. MTA's client has no timer: it refuses a new entry until the server's word
// arrives (CClientPed.cpp:6558, cleared at CPacketHandler.cpp:1796).
constexpr uint64_t kReplyWaitMs = 10000;

// The replay's apply latch, for the length of one synchronous verb call: the destroy seam asks it whether a destroy is
// the replay's. `target` is a raw pointer compared by `==`: at the seam's POST the actor already carries the engine's
// dying flags, so a CachedObjRef would never match it.
struct Latch {
    void* target = nullptr;
    bool destroyed = false;
};
Latch g_latch;

struct Latched {
    explicit Latched(void* target) { g_latch = Latch{target, false}; }
    ~Latched() { g_latch = Latch{}; }
    Latched(const Latched&) = delete;
    Latched& operator=(const Latched&) = delete;
};

// A request whose wait ran out, kept until the host answers it, so a grant that still arrives is answered with an abort
// and the host's reservation is always ended.
struct Expired {
    uint16_t id = 0;
    uint32_t eid = 0;
};
std::vector<Expired> g_expired;

// The last reply that matched no record, and how many there have been.
dev::LastReply g_lastStale;
uint32_t g_lateGrantsAborted = 0;

// The drill hooks (dev:: below): inert until a drill calls one.
ue_wrap::CachedObjRef g_destroyInReplay;   // destroyed inside the next replay, after its verb
bool g_holdCommits = false;                // a commit is queued, not sent, until ReleaseHeldCommits
bool g_holdReplay = false;                 // a grant parks its replay
void (*g_beforeVerb)(void* target) = nullptr;   // called on the target right before the replay's verb
uint32_t g_refused[coop::net::kPropActReasons] = {};   // replies taken as refused, per reason
uint32_t g_hostCancels = 0;                // the host's own calls cancelled for a reservation

// A commit the transport refused stays at the head and is sent again, so the host's reservation is always ended. The
// order of the queue is the order the host must see (the Default lane pairs by it).
struct QueuedCommit {
    coop::net::PropActCommitPayload payload;
    bool refusedLogged = false;
};
std::deque<QueuedCommit> g_commits;

// `released` sends a queue the drill is holding (dev::ReleaseHeldCommits).
void DrainCommits(bool released = false) {
    if (!detail::SessionPtr() || (g_holdCommits && !released)) return;
    while (!g_commits.empty()) {
        QueuedCommit& head = g_commits.front();
        if (!detail::SessionPtr()->SendReliableToSlot(0, ReliableKind::PropActCommit, &head.payload, sizeof(head.payload))) {
            if (!head.refusedLogged) {
                head.refusedLogged = true;
                UE_LOGW("prop_act: commit id %u refused by the transport -- kept, sent again",
                        static_cast<unsigned>(head.payload.id));
            }
            return;
        }
        g_commits.pop_front();
    }
}

void QueueCommit(const coop::net::PropActCommitPayload& c) {
    g_commits.push_back(QueuedCommit{c, false});
    DrainCommits();
}

void SendCommit(uint8_t committed, uint8_t flags = 0) {
    QueueCommit(coop::net::PropActCommitPayload{g_rec.id, committed, flags, g_rec.eid});
    UE_LOGI("prop_act: commit id %u eid %u -> %s flags %u", static_cast<unsigned>(g_rec.id),
            static_cast<unsigned>(g_rec.eid), committed == 0 ? "aborted" : committed == 1 ? "committed" : "applied",
            static_cast<unsigned>(flags));
}

// A granted unpack (an MRE, a first aid kit): the host rolls the contents on its own copy and they reach this peer as
// its spawns, so this copy is only removed. Opening it here too would roll a second, client-only set. Replay plays the
// opening (the MRE's, for both) once the destroy has happened.
bool UnpackOnHost(void* target) { return E::DestroyActor(target); }

// The record's verb, as the player's press runs it, on the target. False when the verb could not run at all (a
// function that does not resolve, a player or target that is not live), as distinct from a verb that ran and bailed.
bool RunVerb(void* target, void* local) {
    switch (g_rec.row) {
    case kPocket: {
        bool taken = false;
        return E::CallPutObjectInventory2(local, target, g_rec.noNotify, taken);
    }
    case kHold: {
        bool collected = false;
        return E::CallMainPlayerHoldObject(local, target, collected);
    }
    case kUnpack:
    case kConvert:   // the host converts its own copy, and what it makes reaches this peer as its spawns
        return UnpackOnHost(target);
    case kFood:
    case kPills:
    case kSnack:
        return PU::CallActionOptionIndex(target, local, g_rec.hitComponent.Get(), g_rec.hitLocation, g_rec.action,
                                         g_rec.lookAt.Get());
    case kSoap: {
        // The CURRENT hand view: the sponge the player holds now, not the one it held when it pressed.
        E::MainPlayerGrabState g{};
        if (!E::ReadMainPlayerGrabState(local, g)) return false;
        return PU::CallPlayerUsedOn(target, local, g_rec.hitComponent.Get(), g_rec.hitLocation, g_rec.lookAt.Get(),
                                    g.holdingActor, g_rec.holdPropName);
    }
    case kFamily: {
        const auto* fam = coop::prop_act_families::Find(g_rec.family);
        return fam && fam->runVerb && fam->runVerb(target, local, g_rec.verb);
    }
    default:
        return false;
    }
}

// The granted verb, replayed under the latch. The commit says whether the target died inside the call: the verb can
// bail (no space, full, too heavy, too cold) and leave the prop where it was.
void Replay() {
    void* const target = g_rec.target.Get();
    if (!target) {
        SendCommit(0);
        Close();
        return;
    }
    void* const local = coop::players::Registry::Get().Local();
    bool destroyed = false;
    bool ran = false;
    ue_wrap::FVector unpackAt{};   // an unpack's place, read while it stands: its opening is heard there after the destroy
    const bool hearsUnpack = g_rec.row == kUnpack && E::TryGetActorLocation(target, unpackAt);
    const bool snack = g_rec.row == kSnack;
    coop::snack_act::CopyState before, after;   // a snack's copy around the replay, read inside the latch
    {
        Latched scope(target);
        const coop::snack_act::WrapperRefusal refusal(snack ? target : nullptr);
        if (snack) before = coop::snack_act::ReadCopy(target);
        if (g_beforeVerb) g_beforeVerb(target);   // a drill's state that must hold at the verb itself
        ran = RunVerb(target, local);
        // A drill's second destroy, inside the latch: it is not the target, so the seam treats it as any destroy.
        if (void* const extra = g_destroyInReplay.Get()) E::DestroyActor(extra);
        g_destroyInReplay.Reset();
        destroyed = g_latch.destroyed;
        if (snack && !destroyed) after = coop::snack_act::ReadCopy(target);
    }
    // A snack's commit says what the replay did to its copy: it ended, or the eater ran and what changed. A copy the
    // replay left unread is aborted, and the host then publishes its own state to put this copy back.
    if (snack) {
        const coop::snack_act::CommitWords w = coop::snack_act::CommitFor(ran, destroyed, before, after);
        if (destroyed) coop::remote_prop::UnregisterPropMirror(g_rec.eid);
        else if (!ran) UE_LOGW("prop_act: the replay of row %u could not run -- aborted", static_cast<unsigned>(g_rec.row));
        SendCommit(w.committed, w.flags);
        Close();
        return;
    }
    // The destroy decides, not the verb's return: a verb that destroyed its target and then failed still commits, since
    // this copy is gone and its key parked.
    if (destroyed) {
        SendCommit(1);
        coop::remote_prop::UnregisterPropMirror(g_rec.eid);
        if (hearsUnpack) coop::prop_sound::PlayMreOpenAt(local, unpackAt);
    } else {
        if (!ran) UE_LOGW("prop_act: the replay of row %u could not run -- aborted", static_cast<unsigned>(g_rec.row));
        const auto* fam = g_rec.row == kFamily ? coop::prop_act_families::Find(g_rec.family) : nullptr;   // a registered family's target stays: its word
        SendCommit(ran && fam && fam->commitWord ? fam->commitWord(target, g_rec.verb) : 0);
    }
    Close();
}

void NoteStale(const coop::net::PropActReplyPayload& p) {
    g_lastStale = dev::LastReply{p.id, p.granted, p.reason, g_lastStale.count + 1};
    const auto it = std::find_if(g_expired.begin(), g_expired.end(), [&](const Expired& e) { return e.id == p.id; });
    if (it == g_expired.end()) return;
    // The host answered this request after the wait ran out. A grant has reserved the prop, so it is ended with an
    // abort (MTA's client has no late reply to answer: its entry waits for the server's word); a refusal reserved nothing.
    if (p.granted == 1 && p.reason == 0) {
        QueueCommit(coop::net::PropActCommitPayload{it->id, 0, 0, it->eid});
        ++g_lateGrantsAborted;
    }
    g_expired.erase(it);
}

}  // namespace

namespace internal {

// Is this call the replay running now? The gate cannot tell a reflected call of ours from a drill's, so the latch does.
bool ReplayingTarget(void* target) { return g_latch.target && g_latch.target == target; }

bool ReplayInProgress() { return g_latch.target != nullptr; }

// The host's own take or use of a prop another slot has reserved is cancelled for the round trip.
sg::Verdict HostPre(void* target) {
    if (!target || !coop::prop_hold::ReservedByOther(target, 0)) return sg::Verdict::Run;
    ++g_hostCancels;
    ShowBusy();
    return sg::Verdict::Cancel;
}

ReplyAction DecideReply(bool pending, uint16_t pendingId, const coop::net::PropActReplyPayload& p) {
    if (!pending || p.id != pendingId) return ReplyAction::Stale;
    if (p.granted == 1 && p.reason == 0) return ReplyAction::Granted;
    if (p.granted == 0 && p.reason >= 1 && p.reason < coop::net::kPropActReasons) return ReplyAction::Refused;
    return ReplyAction::BadReason;
}

const char* ReplyActionName(ReplyAction a) {
    switch (a) {
    case ReplyAction::Stale:     return "stale";
    case ReplyAction::Refused:   return "refused";
    case ReplyAction::BadReason: return "bad-reason";
    case ReplyAction::Granted:   return "granted";
    }
    return "";
}

}  // namespace internal

void OnReply(const coop::net::PropActReplyPayload& p) {
    UE_ASSERT_GAME_THREAD("prop_act_request::OnReply");
    const internal::ReplyAction action = internal::DecideReply(g_rec.open, g_rec.id, p);
    const uint64_t after = g_rec.open ? coop::net::NowMs() - g_rec.sentMs : 0;
    UE_LOGI("prop_act: reply id %u -> %s after %llu ms", static_cast<unsigned>(p.id), internal::ReplyActionName(action),
            static_cast<unsigned long long>(after));
    switch (action) {
    case internal::ReplyAction::Stale:
        NoteStale(p);
        return;
    case internal::ReplyAction::BadReason:
        ShowBadReason();
        Close();
        return;
    case internal::ReplyAction::Refused:
        if (p.reason < coop::net::kPropActReasons) ++g_refused[p.reason];
        ShowRefusal(p.reason);
        Close();
        return;
    case internal::ReplyAction::Granted:
        if (g_holdReplay) {
            g_rec.replayHeld = true;
            return;
        }
        // The host applied at the grant, or ran the verb itself: no replay, no commit.
        if (const auto* fam = coop::prop_act_families::Find(g_rec.family);
            g_rec.row == kFamily && fam && fam->apply != coop::prop_act_families::Apply::AtCommit) { Close(); return; }
        Replay();
        return;
    }
}

bool NoteSeamDestroy(void* actor) {
    if (!g_latch.target || actor != g_latch.target) return false;
    g_latch.destroyed = true;
    return true;
}

namespace detail {

// The pending record's wait and the unsent commits, once per tick.
void TickPending() {
    Pending& rec = Record();
    if (!rec.open && g_commits.empty()) return;
    UE_ASSERT_GAME_THREAD("prop_act_request::Tick");
    DrainCommits();
    if (!rec.open) return;
    if (rec.replayHeld) {
        // A drill parked this replay until the host's destroy reaches the mirror: the host then holds a reservation
        // for a prop that is gone, and the abort ends it.
        if (!rec.target.Get()) {
            SendCommit(0);
            Close();
        }
        return;
    }
    const uint64_t waited = coop::net::NowMs() - rec.sentMs;
    if (waited < kReplyWaitMs) return;
    UE_LOGI("prop_act: request id %u eid %u expired after %llu ms", static_cast<unsigned>(rec.id),
            static_cast<unsigned>(rec.eid), static_cast<unsigned long long>(waited));
    g_expired.push_back(Expired{rec.id, rec.eid});
    ShowNotAsked();
    Close();
}

void ResetReplay() {
    g_commits.clear();
    g_latch = Latch{};
    g_expired.clear();
    g_lastStale = dev::LastReply{};
    g_lateGrantsAborted = 0;
    g_destroyInReplay.Reset();
    g_holdCommits = false;
    g_holdReplay = false;
    g_beforeVerb = nullptr;
    std::fill(std::begin(g_refused), std::end(g_refused), 0u);
    g_hostCancels = 0;
}

}  // namespace detail

namespace dev {

LastReply LastStaleReply() { return g_lastStale; }
void DestroyInsideNextReplay(void* actor) { g_destroyInReplay.Set(actor); }
void HoldCommits(bool on) { g_holdCommits = on; }
void ReleaseHeldCommits() { DrainCommits(true); }
void HoldReplayUntilGone(bool on) { g_holdReplay = on; }
void SetBeforeVerb(void (*fn)(void* target)) { g_beforeVerb = fn; }
uint32_t RefusedCount(coop::net::PropActReason reason) {
    const size_t i = static_cast<size_t>(reason);
    return i < coop::net::kPropActReasons ? g_refused[i] : 0u;
}
uint32_t HostCancels() { return g_hostCancels; }
uint32_t LateGrantsAborted() { return g_lateGrantsAborted; }
size_t ExpiredPending() { return g_expired.size(); }

}  // namespace dev

}  // namespace coop::prop_act_request
