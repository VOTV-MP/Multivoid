// coop/creatures/erie_sync.cpp -- see coop/creatures/erie_sync.h.
//
// 0.9.0n eriePlushLive_C. playerUsedOn returns at once while the Erie eats (state 2) or the player's holding_actor is no
// prop; else a list_food row is eaten: the hand's actor ends (K2_DestroyActor), the eat montage plays and addRep runs.
// addDamage runs bonked whatever its actor. slice mints an erieChop_C below the Erie and ends it. actionOptionIndex 7
// mints the Erie's erieDrag with its rep, has the player pick it up (pickupObjectDirect) and ends the Erie.
//
// The host's judge is the project's own: a per-sender IntentQueue at IntentBudget{4,4} that queues past the rate and
// refuses past the cap, the sender's world and life, IntentTarget::Resolve for the Erie and the sender's reach of it,
// and a hold on the requester-feedback seams until they stand, as coop/props/chip_scrap_sync does.

#include "coop/creatures/erie_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the Erie drill's red arms
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/session/net_pump.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <optional>
#include <chrono>
#include <cstring>
#include <string>
#include <utility>

namespace coop::erie_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace OI = ue_wrap::object_index;
namespace RF = coop::requester_feedback;
namespace HC = coop::hand_carry;
namespace SR = ue_wrap::save_record;
namespace W  = coop::save_record_wire;

UE_FACT_FN(kRowAction, "erie_sync", L"eriePlushLive_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowUsedOn, "erie_sync", L"eriePlushLive_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowDamage, "erie_sync", L"eriePlushLive_C", L"addDamage", Declared);
UE_FACT_FN(kRowSlice, "erie_sync", L"eriePlushLive_C", L"slice", Declared);
constexpr int kTagAction = 0x45524931, kTagUsedOn = 0x45524932, kTagDamage = 0x45524933, kTagSlice = 0x45524934;  // 'ERI1'..
struct Watch { const ue_wrap::facts::Function* row; int tag; };
constexpr Watch kWatches[] = {{&kRowAction, kTagAction}, {&kRowUsedOn, kTagUsedOn}, {&kRowDamage, kTagDamage}, {&kRowSlice, kTagSlice}};
constexpr int kWatchCount = static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0]));

constexpr const wchar_t* kErieClass = L"eriePlushLive_C";
constexpr uint8_t kPickUp = 7;
// The lane's reach: twice mainPlayer.armLength (200), the look-at trace a use and a hit reach along. The authority adds
// the Erie's bounds and its 600 uu allowance for a puppet's pose lagging its sender.
constexpr float kReachUU = 400.f;
// An act is a click or a swing, so an honest sender's rate is a few a second at the most: the bound is only felt by a
// stalled or flooding client, and past it an ask waits in the queue.
constexpr N::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t kMaxPending = 8;
constexpr size_t kMaxOpen = 8;   // CLIENT: the asks awaiting an answer

std::atomic<N::Session*> g_session{nullptr};
enum class Reg : uint8_t { Pending, Registered, Refused };
Reg g_reg[kWatchCount] = {};
bool g_settled = false;
Counts g_counts;
N::RefusalTally g_tally{"erie_sync"};
coop::blob_chunks::Assembler g_asm;
uint32_t g_seq = 0;

bool IsClient() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == N::Role::Client;
}

// The Erie drill's reds (developer knobs, off): the client lets its own acts run on its copy; the host skips the reach.
bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::erie_gate_off);
    return s;
}
// The Erie drill's join red: a joiner keeps the living Eries its own save load made.
bool TwinKeep() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::erie_twin_keep);
    return s;
}

bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::erie_reach_off);
    return s;
}

bool IsErie(void* obj) {
    void* const base = OI::ClassByName(kErieClass);
    return obj && base && R::IsLive(obj) && R::IsDescendantOfAny(R::ClassOf(obj), &base, 1);
}

// The living Eries of this world, of the three classes: the game saves them, so a save load makes them on every machine.
constexpr const wchar_t* kErieClasses[] = {L"eriePlushLive_C", L"eriePlushLive_evil_C", L"eriePlushLive_good_C"};
template <class F>
void ForEachErie(F&& fn) {
    for (const wchar_t* cls : kErieClasses) {
        void* found[64];
        const int n = ue_wrap::world_instances::Find(cls, found, 64);
        for (int i = 0; i < n; ++i) fn(found[i]);
    }
}
bool g_standingEnrolled = false;   // HOST: this session's standing Eries are on the world-actor lane

uint32_t EidOf(void* actor) {
    const EL::ElementId e = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
}

// ---- CLIENT ----

struct Open {
    uint32_t request = 0;
    uint8_t op = 0;
    HC::Pledge pledge;
};
std::vector<Open> g_open;
uint32_t g_nextRequest = 1;

R::ParamOffset g_actionOff{L"action"}, g_playerOff{L"player"}, g_actorOff{L"actor"}, g_cleanOff{L"clean"};

void* ParamObj(const sg::Call& c, R::ParamOffset& o) {
    const int32_t off = o.Of(c.function);
    void* v = nullptr;
    if (off >= 0 && c.locals) std::memcpy(&v, c.locals + off, sizeof(v));
    return v;
}

const char* OpName(uint8_t op) { return op == kFeed ? "feed" : op == kHit ? "hit" : op == kCut ? "cut" : "?"; }

void Ask(uint8_t op, uint32_t eid, bool clean, const HC::Capture* cap) {
    if (g_open.size() >= kMaxOpen) {
        UE_LOGW("erie_sync: CLIENT %zu asks await the host -- this %s of Erie eid %u is not sent", g_open.size(), OpName(op), eid);
        return;
    }
    const uint32_t request = g_nextRequest++;
    if (!SendAsk(EncodeAsk(static_cast<Op>(op), request, eid, clean, cap ? &cap->record : nullptr))) {
        UE_LOGW("erie_sync: CLIENT this %s of Erie eid %u was not sent (the session refused it)", OpName(op), eid);
        return;
    }
    Open o;
    o.request = request;
    o.op = op;
    if (cap) o.pledge = cap->pledge;
    g_open.push_back(std::move(o));
    ++g_counts.asked;
    UE_LOGI("erie_sync: CLIENT this player's %s of Erie eid %u is asked of the host (request %u)", OpName(op), eid, request);
}

sg::Verdict OnPre(const sg::Call& c) {
    if (!IsClient() || !c.object || !coop::net_pump::IsInAnnouncedWorld(c.object)) return sg::Verdict::Run;
    const uint32_t eid = EidOf(c.object);
    if (!eid) return sg::Verdict::Run;   // a copy no host Erie names: its own
    if (GateOff()) {
        UE_LOGI("erie_sync: erie_gate_off -- this client's act on Erie eid %u runs on its own copy", eid);
        return sg::Verdict::Run;
    }
    void* const me = coop::players::Registry::Get().Local();
    switch (c.tag) {
    case kTagAction: {
        const int32_t off = g_actionOff.Of(c.function);
        if (off >= 0 && c.locals && c.locals[off] == kPickUp && ++g_counts.pickUps <= 3)
            UE_LOGI("erie_sync: CLIENT this player's pick-up of Erie eid %u is not run -- no client hand carries the drag", eid);
        return sg::Verdict::Cancel;
    }
    case kTagUsedOn: {
        // The body reads the player's own holding_actor: an empty hand, or one that is no prop, does nothing.
        if (ParamObj(c, g_playerOff) != me) return sg::Verdict::Cancel;
        void* const held = HC::LocalHeld();
        std::optional<HC::Capture> cap = held ? HC::CaptureHeld(held) : std::nullopt;
        if (cap) Ask(kFeed, eid, false, &*cap);
        else if (held) UE_LOGW("erie_sync: CLIENT the held item's record did not capture -- the feed of Erie eid %u is not sent", eid);
        return sg::Verdict::Cancel;
    }
    case kTagDamage:
        // This player's hit: the host bonks its Erie. Any other cause is the host's own.
        if (me && ParamObj(c, g_actorOff) == me) Ask(kHit, eid, false, nullptr);
        return sg::Verdict::Cancel;
    case kTagSlice: {
        const int32_t off = g_cleanOff.Of(c.function);
        Ask(kCut, eid, off >= 0 && c.locals && c.locals[off] != 0, nullptr);
        return sg::Verdict::Cancel;
    }
    default:
        return sg::Verdict::Run;
    }
}

void RegisterWatches() {
    for (int i = 0; i < kWatchCount; ++i) {
        if (g_reg[i] != Reg::Pending) continue;
        if (sg::WatchName(*kWatches[i].row, kWatches[i].tag, &OnPre, nullptr)) {
            g_reg[i] = Reg::Registered;
            continue;
        }
        g_reg[i] = Reg::Refused;
        UE_LOGE("erie_sync: the script-body gate refused the watch on '%ls' -- a client's act there runs on its own copy",
                kWatches[i].row->Name());
    }
}

// ---- HOST ----

struct Ask_ {
    uint8_t op = 0;
    uint32_t request = 0;
    uint32_t eid = 0;
    bool clean = false;
    SR::SaveRecord record;
    uint64_t arrivedMs = 0;
};
struct Slot {
    N::IntentQueue<Ask_> queue;
    bool waitSaid = false;   // a wait for the body or the seams, said once a streak
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

void Answer(N::Session& s, uint8_t slot, const Ask_& a, bool done, Why why) {
    N::EriePlushAnswerPayload p{};
    p.request = a.request;
    p.op = a.op;
    p.done = done ? 1 : 0;
    p.why = static_cast<uint8_t>(why);
    s.SendReliableToSlot(slot, N::ReliableKind::EriePlushAnswer, &p, sizeof(p));
}

// A refusal: counted, said through the tally, and answered to the asker where it could know nothing of it.
void Refuse(N::Session& s, uint8_t slot, const Ask_* a, Why why) {
    ++g_counts.refused;
    ++g_counts.refusedBy[static_cast<int>(why)];
    g_tally.Note(slot, WhyName(why), std::chrono::steady_clock::now());
    if (a && why != Why::Malformed && why != Why::QueueFull && why != Why::Dead && why != Why::NotWorldReady)
        Answer(s, slot, *a, false, why);
}

// The lane's rule for a fed record's class: the Erie's own body judges the food (a list_food row), so every class the
// hand lane shows is let on.
HC::TailVerdict AllowAny(void*, const SR::SaveRecord&, const char**) { return HC::TailVerdict::Ok; }

bool Run(void* obj, const wchar_t* fn, void* player, void* hold, const bool* clean) {
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(obj), fn));
    if (!pf.valid()) return false;
    if (player) pf.Set<void*>(L"player", player);
    if (hold) pf.Set<void*>(L"holdObject", hold);
    if (clean) pf.Set<bool>(L"clean", *clean);
    return ue_wrap::Call(obj, pf);
}

// False keeps the ask at its sender's queue head: the host has no puppet or body for the sender yet, or the
// requester-feedback seams are still settling. Everything else is run or refused, and consumed.
bool Execute(N::Session& s, const Ask_& a, uint8_t slot) {
    Slot& sl = g_slots[slot];
    const auto wait = [&](const char* what) {
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("erie_sync: HOST slot %u's %s waits: %s", static_cast<unsigned>(slot), OpName(a.op), what);
        }
        return false;
    };
    if (!s.IsSlotWorldReady(slot)) return Refuse(s, slot, &a, Why::NotWorldReady), true;
    const coop::players::PuppetLife life = coop::players::Registry::Get().LifeOf(slot);
    if (life == coop::players::PuppetLife::None) return wait("the host has no puppet for it yet");
    if (life == coop::players::PuppetLife::Dead) return Refuse(s, slot, &a, Why::Dead), true;
    if (RF::Refused()) return Refuse(s, slot, &a, Why::SeamsRefused), true;
    if (!RF::Ready()) return wait("the requester-feedback seams are not up yet");
    const EL::IntentTarget target = EL::IntentTarget::ForClientIntent(s, slot, kReachUU);
    if (!target.HasBody()) return wait("the host has no body for it yet");
    const EL::IntentSubject sub = target.Resolve(static_cast<EL::ElementId>(a.eid), EL::ElementType::WorldActor);
    void* const erie = sub.outcome == EL::IntentOutcome::WrongType ? nullptr : sub.actor;
    if (!IsErie(erie)) return Refuse(s, slot, &a, Why::NoErie), true;
    if (sub.outcome != EL::IntentOutcome::Ok && !ReachOff()) return Refuse(s, slot, &a, Why::OutOfReach), true;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const puppet = rp && rp->valid() ? rp->GetActor() : nullptr;
    bool ran = false, done = false;
    if (a.op == kFeed) {
        // The hold the sender announced ahead of the ask is applied first, so the record is judged against that hand.
        coop::hand_item::ApplyOwedNow(s, slot);
        const char* why = "";
        if (HC::JudgeTail(a.record, slot, a.arrivedMs, &AllowAny, &why) != HC::TailVerdict::Ok) {
            UE_LOGI("erie_sync: HOST slot %u's feed of Erie eid %u: the record is not the hand's (%s)", static_cast<unsigned>(slot), a.eid, why);
            return Refuse(s, slot, &a, Why::NotHeld), true;
        }
        HC::HandScope hand(slot, a.record);
        if (!hand.ok() || !puppet) return Refuse(s, slot, &a, Why::NotHeld), true;
        E::MainPlayerGrabState gs{};
        E::ReadMainPlayerGrabState(puppet, gs);
        {
            RF::Scope feedback(slot, a.request);   // the eat's sounds are the feeder's
            ran = Run(erie, L"playerUsedOn", puppet, gs.holdingActor, nullptr);
        }
        done = ran && hand.Consumed();
        hand.Close();
        if (ran && !done) return Refuse(s, slot, &a, Why::NotEaten), true;
    } else {
        RF::Scope feedback(slot, a.request);
        ran = a.op == kHit ? Run(erie, L"bonked", nullptr, nullptr, nullptr) : Run(erie, L"slice", nullptr, nullptr, &a.clean);
        done = ran;
    }
    if (!ran) return Refuse(s, slot, &a, Why::NotRun), true;
    ++g_counts.done[a.op];
    Answer(s, slot, a, true, Why::kCount);
    UE_LOGI("erie_sync: HOST slot %u's %s ran on Erie eid %u (request %u)", static_cast<unsigned>(slot), OpName(a.op), a.eid, a.request);
    return true;
}

}  // namespace

const char* WhyName(Why w) {
    switch (w) {
    case Why::Malformed:     return "a malformed ask";
    case Why::QueueFull:     return "the sender's queue is full";
    case Why::NotWorldReady: return "the sender's world is not ready";
    case Why::Dead:          return "the sender is dead";
    case Why::SeamsRefused:  return "the requester-feedback seams are refused";
    case Why::NoErie:        return "no living Erie answers to the ask";
    case Why::OutOfReach:    return "the Erie is out of the sender's reach";
    case Why::NotHeld:       return "the fed record is not what the sender's hand holds";
    case Why::NotRun:        return "the Erie's body did not run";
    case Why::NotEaten:      return "the Erie did not eat the item";
    case Why::kCount:        break;
    }
    return "?";
}

std::vector<uint8_t> EncodeAsk(Op op, uint32_t request, uint32_t eid, bool clean, const SR::SaveRecord* record) {
    std::vector<uint8_t> b;
    W::AppU8(b, static_cast<uint8_t>(op));
    W::AppU32(b, request);
    W::AppU32(b, eid);
    W::AppU8(b, clean ? 1 : 0);
    if (record) W::SerSave(b, *record);
    return b;
}

bool SendAsk(const std::vector<uint8_t>& blob) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && coop::blob_chunks::SendBlob(s, N::ReliableKind::EriePlushAsk, ++g_seq, blob);
}

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    RegisterWatches();
}

void Tick() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (!g_settled) {
        sg::ResolvePendingNames();
        int live = 0, pending = 0;
        for (int i = 0; i < kWatchCount; ++i) {
            if (g_reg[i] == Reg::Pending) ++pending;
            else if (g_reg[i] == Reg::Registered && sg::NameWatchLive(*kWatches[i].row, kWatches[i].tag)) ++live;
        }
        if (live == kWatchCount) {
            g_settled = true;
            UE_LOGI("erie_sync: the Erie's pick-up, feed, hit and cut gates are live");
        } else if (pending == 0 && sg::PendingNameCount() == 0 && live > 0) {
            g_settled = true;
            UE_LOGE("erie_sync: %d of %d Erie gates are dead -- those acts of a client run on its own copy", kWatchCount - live, kWatchCount);
        }
    }
    const auto now = std::chrono::steady_clock::now();
    g_tally.Flush(now);
    if (!g_asm.Idle()) g_asm.Sweep(now, std::chrono::seconds(20));
    if (s->role() != N::Role::Host) return;
    // The Eries that stood before the session (the save's, or born before hosting) were never seen by the catch: they are
    // enrolled once, at its start, so a joiner gets them in its snapshot as it gets every Erie born after.
    if (!g_standingEnrolled && coop::world_actor_sync::IsInstalled()) {
        g_standingEnrolled = true;
        int enrolled = 0;
        ForEachErie([&](void* e) { enrolled += !EidOf(e) && coop::world_actor_sync::HostEnrollExSpawn(e) ? 1 : 0; });
        if (enrolled) UE_LOGI("erie_sync: HOST %d standing living Erie(s) enrolled on the world-actor lane", enrolled);
    }
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const Ask_& a) {
            if (!Execute(*s, a, slot)) return N::Served::Wait;   // a wait runs nothing: no token spent
            sl.waitSaid = false;
            if (slot < 16) ++g_counts.served[slot];
            return N::Served::Done;
        });
    }
}

void OnAskChunk(const N::BlobChunkPayload& p, uint8_t slot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Host || slot < 1 || slot >= N::kMaxPeers) return;
    std::vector<uint8_t> b;
    if (!g_asm.OnChunk(p, slot, b)) return;
    Ask_ a;
    size_t o = 0;
    uint8_t clean = 0;
    const bool ok = W::RdU8(b, o, a.op) && W::RdU32(b, o, a.request) && W::RdU32(b, o, a.eid) && W::RdU8(b, o, clean) &&
                    a.op >= kFeed && a.op <= kCut && clean <= 1 && a.eid != 0 && (a.op != kFeed || W::DeSave(b, o, a.record)) &&
                    o == b.size();
    if (!ok) return Refuse(*s, slot, nullptr, Why::Malformed);
    a.clean = clean != 0;
    a.arrivedMs = N::NowMs();
    if (slot < 16) ++g_counts.received[slot];
    const Ask_ copy = a;
    if (!g_slots[slot].queue.Push(std::move(a), kMaxPending)) Refuse(*s, slot, &copy, Why::QueueFull);
}

void OnAnswer(const N::EriePlushAnswerPayload& p) {
    if (!IsClient()) return;
    for (size_t i = 0; i < g_open.size(); ++i) {
        if (g_open[i].request != p.request) continue;
        Open o = std::move(g_open[i]);
        g_open.erase(g_open.begin() + static_cast<std::ptrdiff_t>(i));
        ++g_counts.answers;
        if (p.done && o.op == kFeed) {
            ++g_counts.fed;
            HC::OnConsumed(o.pledge);   // the item is destroyed if the hand still holds the one pledged; said there either way
        }
        UE_LOGI("erie_sync: CLIENT the host %s this player's %s (request %u%s%s)", p.done ? "ran" : "refused", OpName(o.op), p.request,
                p.done ? "" : ": ", p.done ? "" : WhyName(static_cast<Why>(p.why)));
        return;
    }
    UE_LOGW("erie_sync: CLIENT an answer to request %u, which this client has no ask of -- dropped", p.request);
}

void OnJoinSnapshotComplete() {
    if (!IsClient()) return;
    // Every living Erie of the host's world is a mirror by now; one no element names is this client's own save load's twin.
    std::vector<void*> twins;
    ForEachErie([&](void* e) { if (!EidOf(e)) twins.push_back(e); });
    if (twins.empty()) return;
    if (TwinKeep()) {
        UE_LOGI("erie_sync: erie_twin_keep -- this joiner keeps %zu living Erie(s) of its own save load", twins.size());
        return;
    }
    for (void* e : twins) E::DestroyActor(e);
    UE_LOGI("erie_sync: CLIENT %zu living Erie(s) of this joiner's own save load retired: the host's are its mirrors", twins.size());
}

Counts GetCounts() { return g_counts; }

void OnPeerLeftSlot(int slot) {
    if (slot > 0 && slot < static_cast<int>(N::kMaxPeers)) g_asm.ClearSlot(static_cast<uint8_t>(slot));
}

void OnDisconnect() {
    if (g_counts.asked || g_counts.refused || g_counts.done[kFeed] || g_counts.done[kHit] || g_counts.done[kCut])
        UE_LOGI("erie_sync: session end -- asked %u, pick-ups cancelled %u, fed %u, hits %u, cuts %u, refused %u", g_counts.asked,
                g_counts.pickUps, g_counts.done[kFeed], g_counts.done[kHit], g_counts.done[kCut], g_counts.refused);
    g_asm.Clear();
    g_tally.Clear();
    g_open.clear();
    g_standingEnrolled = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::erie_sync
