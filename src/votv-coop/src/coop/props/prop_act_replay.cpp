// coop/props/prop_act_replay.cpp -- the host's answer to a client's ask, and the granted replay under its latch; see
// coop/props/prop_act_request.h.
//
// A refusal shows a line (unless the host's hint came ahead of the reply) and closes the record; a grant replays the game's
// verb on the client's copy under the latch the destroy seam asks, and sends the commit. A commit the transport refused is kept and sent again, and an ask
// given up is withdrawn. The ask and the pending record are prop_act_ask.cpp's.

#include "coop/props/prop_act_request.h"
#include "prop_act_request_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_lines.h"
#include "coop/props/prop_hold.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/prop_sound.h"
#include "coop/props/remote_prop.h"
#include "coop/props/snack_act.h"
#include "coop/requester_feedback/requester_feedback.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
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

// An ask given up, kept for a reply that was already on its way: the reply's age is said, and a HostRun family's ask that ran out
// hears the host's real answer through its onReply (a coin kept at the timeout resolves late, correctly); the timeout itself calls
// nothing, which keeps what the cancelled use kept. The family and the verb are kept for that. A wanted-state ask SUPERSEDED by a
// later press (or dropped past the cap) is answered with nothing: only the newest ask for a target is the press's answer.
struct Expired {
    uint16_t id = 0;
    uint32_t eid = 0;
    uint8_t family = 0;
    char verb[coop::net::kPropActVerbBytes] = {};
    bool superseded = false;
    uint64_t sentMs = 0;   // a late reply says its age
};
std::vector<Expired> g_expired;
// Bounded, since a withdrawn ask is mostly never answered: past it the oldest is forgotten, and its late reply is plain stale.
constexpr size_t kMaxExpired = 64;

// An ask given up is said with what the host has sent since it went: a join gate that stays shut lets through the fast lane and
// the join's own snapshot alone. Counts, not a conclusion. The session's first is a warning.
bool g_expirySaid = false;

void SayExpired(const char* what, const Pending& rec, uint64_t waited) {
    const coop::net::HostArrivals now = coop::net::ArrivalsFromHost();
    char said[320];
    std::snprintf(said, sizeof(said),
                  "prop_act: %s id %u eid %u expired after %llu ms -- since the send the host's ordered lane brought %u messages, "
                  "%u of them the join's own, and the fast lane %u",
                  what, static_cast<unsigned>(rec.id), static_cast<unsigned>(rec.eid), static_cast<unsigned long long>(waited),
                  now.ordered - rec.atSend.ordered, now.joinOwn - rec.atSend.joinOwn, now.fast - rec.atSend.fast);
    if (g_expirySaid) {
        UE_LOGI("%s", said);
    } else {
        g_expirySaid = true;
        UE_LOGW("%s", said);
    }
}

// The last reply that matched no record, and how many there have been.
dev::LastReply g_lastStale;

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

// An ask given up is taken back with the commit word of 0: the host stops counting it in the queue, or ends the reservation a
// grant on its way made. It keeps its place behind a commit the transport refused. MTA's client ends an entry it asked for
// with a word of its own too (VEHICLE_NOTIFY_IN_ABORT, CGame.cpp:3419); an ask still waiting has no like there, since MTA
// answers or drops an action at once (:3025, :3350).
void Withdraw(uint16_t id, uint32_t eid, bool superseded) {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::ask_withdraw_off);   // [dev] the red
    if (off) return;
    QueueCommit(coop::net::PropActCommitPayload{id, 0, superseded ? coop::net::kPropActWithdrawnForNewer : uint8_t{0}, eid});
    if (superseded) return;   // one for each press while the host is slow: no line
    UE_LOGI("prop_act: ask id %u eid %u given up -- withdrawn", static_cast<unsigned>(id), static_cast<unsigned>(eid));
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
    bool ragdoll = false, dead = false;
    if (E::ReadMainPlayerRagdollState(local, ragdoll, dead) && dead) {
        UE_LOGI("prop_act: the local player is dead -- the granted verb of row %u is not replayed",
                static_cast<unsigned>(g_rec.row));
        SendCommit(0);
        Close();
        return;
    }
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
        if (g_rec.row == kPocket || g_rec.row == kHold) coop::prop_save_data::ApplyParkedBeforeTake(target);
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
    const Expired late = *it;
    g_expired.erase(it);
    UE_LOGI("prop_act: reply id %u came %llu ms after its ask, late", static_cast<unsigned>(p.id),
            static_cast<unsigned long long>(coop::net::NowMs() - late.sentMs));
    if (late.superseded) return;   // counted above, and nothing more
    const bool granted = p.granted == 1 && p.reason == 0;
    // The host answered this request after the wait ran out. A HostRun family's ask reserved nothing that is still held, so its
    // answer goes to the family, as it would have on time. Any other answer ends nothing here: the withdrawal sent at the giving
    // up ends a reservation the grant made.
    const auto* const fam = coop::prop_act_families::Find(late.family);
    if (fam && fam->apply == coop::prop_act_families::Apply::HostRun) {
        if (fam->onReply) fam->onReply(late.eid, late.verb, granted);
        if (fam->onReplyBytes) fam->onReplyBytes(late.eid, late.verb, granted, static_cast<uint8_t>(granted ? p.detail : 0), static_cast<uint8_t>(granted ? p.count : 0));
    }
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

namespace {

// The family's own word on the answer to its ask (a HostRun family's onReply): the ask is closed, granted or not.
void NotifyFamily(const Pending& rec, bool granted, const coop::net::PropActReplyPayload& p) {
    const auto* const fam = coop::prop_act_families::Find(rec.family);
    if (!fam || fam->apply != coop::prop_act_families::Apply::HostRun) return;
    if (fam->onReply) fam->onReply(rec.eid, rec.verb, granted);
    if (fam->onReplyBytes) fam->onReplyBytes(rec.eid, rec.verb, granted, static_cast<uint8_t>(granted ? p.detail : 0), static_cast<uint8_t>(granted ? p.count : 0));
}

// A refusal's line: the host's hint carries it when it came ahead of the reply (the same request number), and the asker's own
// line says it when it did not.
void ShowRefusalUnlessHinted(const coop::net::PropActReplyPayload& p) {
    if (p.reason < coop::net::kPropActReasons) ++g_refused[p.reason];
    if (!coop::requester_feedback::HintToldFor(coop::prop_act_lines::RefusalSeq(p.id))) ShowRefusal(p.reason);
}

// The reply to a wanted-state ask, matched by its own id: only the newest ask for a target is in the table (a superseded id is
// in the expired list, and its reply is NoteStale's). A HostRun verb is done on the host's copy and told by the state, so a grant
// closes the entry and a refusal shows what a refusal shows.
void OnWantedReply(std::vector<Pending>& wanted, std::vector<Pending>::iterator w, const coop::net::PropActReplyPayload& p) {
    const internal::ReplyAction action = internal::DecideReply(true, w->id, p);
    UE_LOGI("prop_act: reply id %u -> %s after %llu ms (wanted)", static_cast<unsigned>(p.id), internal::ReplyActionName(action),
            static_cast<unsigned long long>(coop::net::NowMs() - w->sentMs));
    const Pending rec = *w;
    wanted.erase(w);
    if (action == internal::ReplyAction::BadReason) ShowBadReason();
    else if (action == internal::ReplyAction::Refused) ShowRefusalUnlessHinted(p);
    NotifyFamily(rec, action == internal::ReplyAction::Granted, p);
}

}  // namespace

void OnReply(const coop::net::PropActReplyPayload& p) {
    UE_ASSERT_GAME_THREAD("prop_act_request::OnReply");
    std::vector<Pending>& wanted = detail::Wanted();
    const auto w = std::find_if(wanted.begin(), wanted.end(), [&](const Pending& e) { return e.id == p.id; });
    if (w != wanted.end()) {
        OnWantedReply(wanted, w, p);
        return;
    }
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
        NotifyFamily(g_rec, false, p);
        Close();
        return;
    case internal::ReplyAction::Refused:
        ShowRefusalUnlessHinted(p);
        NotifyFamily(g_rec, false, p);
        Close();
        return;
    case internal::ReplyAction::Granted:
        if (g_holdReplay) {
            g_rec.replayHeld = true;
            return;
        }
        // The host applied at the grant, or ran the verb itself: no replay, no commit.
        if (const auto* fam = coop::prop_act_families::Find(g_rec.family);
            g_rec.row == kFamily && fam && fam->apply != coop::prop_act_families::Apply::AtCommit) {
            NotifyFamily(g_rec, true, p);
            Close();
            return;
        }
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

void GiveUp(const Pending& rec, bool superseded) {
    Withdraw(rec.id, rec.eid, superseded);
    if (g_expired.size() >= kMaxExpired) g_expired.erase(g_expired.begin());
    Expired e;
    e.id = rec.id;
    e.eid = rec.eid;
    e.family = rec.family;
    std::memcpy(e.verb, rec.verb, sizeof(e.verb));
    e.superseded = superseded;
    e.sentMs = rec.sentMs;
    g_expired.push_back(e);
}

// A wanted-state ask whose reply has not come in the bound is given up: a reply already on its way is still told to its family;
// the timeout itself tells the family nothing.
void ExpireWanted() {
    std::vector<Pending>& wanted = Wanted();
    if (wanted.empty()) return;
    UE_ASSERT_GAME_THREAD("prop_act_request::Tick");
    const uint64_t now = coop::net::NowMs();
    for (size_t i = 0; i < wanted.size();) {
        if (now - wanted[i].sentMs < kReplyWaitMs) {
            ++i;
            continue;
        }
        SayExpired("wanted-state request", wanted[i], now - wanted[i].sentMs);
        GiveUp(wanted[i], false);
        ShowNotAsked();
        wanted.erase(wanted.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

// The pending record's wait and the unsent commits, once per tick.
void TickPending() {
    Pending& rec = Record();
    ExpireWanted();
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
    SayExpired("request", rec, waited);
    GiveUp(rec, false);
    ShowNotAsked();
    Close();
}

void ResetReplay() {
    g_commits.clear();
    g_latch = Latch{};
    g_expired.clear();
    g_expirySaid = false;
    g_lastStale = dev::LastReply{};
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
size_t ExpiredPending() { return g_expired.size(); }

}  // namespace dev

}  // namespace coop::prop_act_request
