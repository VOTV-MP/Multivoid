// coop/world/sleep_events.cpp -- see coop/world/sleep_events.h.

#include "coop/world/sleep_events.h"

#include "coop/dev/sleep_events_red.h"  // [dev] the drill's red arms
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"    // SlotBelow
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/player/sleep_sync.h"
#include "coop/props/active_drive.h"    // NowMs
#include "coop/props/prop_drive_host.h"  // Coast
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/sleep_event_actors.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/daynightcycle.h"

#include <atomic>
#include <cstring>
#include <string>

namespace coop::sleep_events {
namespace {

namespace N   = coop::net;
namespace RED = coop::dev::sleep_events_red;
namespace SEA = ue_wrap::sleep_event_actors;
namespace sg  = ue_wrap::script_gate;

// A dreamer joins the gamemode's `dreamers` in its BeginPlay and leaves it in its Destroyed (dreamer_C's graph; its kin
// inherit both bodies), so the host's state is read after either has run.
UE_FACT_FN(kRowDreamerBegin, "sleep_events", L"dreamer_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowDreamerGone, "sleep_events", L"dreamer_C", L"ReceiveDestroyed", Declared);
constexpr int kTagDreamer = 0x534C4556;  // 'SLEV'
// The host's own wake runs the event's woken, which moves gamemode.bed inside the game: nothing streams that move.
UE_FACT_FN(kRowBedWoken, "sleep_events", L"bedEvent_C", L"woken", Declared);
constexpr int kTagBedWoken = 0x534C5742;  // 'SLWB'

// How near the sleeper's body the bed its rest named must stand to be moved. A sleeper lies on its bed; a bed further off
// is another of the same class, and the game moves only the one slept in.
constexpr float kBedReachCm = 400.f;

// A claim is one nightmare's, a few a night at the most.
constexpr N::IntentBudget kClaimBudget{2.0f, 0.5f};
constexpr size_t kMaxPending = 2;

std::atomic<N::Session*> g_session{nullptr};
DevCounts g_dev;
bool g_watched = false, g_liveSaid = false;

bool Off() { return RED::Is(RED::Red::NoWake); }

N::Session* HostSession() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == N::Role::Host ? s : nullptr;
}

// ---- the wake events (HOST) ----
N::SleepPeerState g_last[N::kMaxPeers] = {};
bool g_woke[N::kMaxPeers] = {};      // a Resting to Awake not yet decided on
bool g_wakeOwed[N::kMaxPeers] = {};  // and its sleeper had lived through the rest

void* BodyOf(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// Nothing streams a prop that was only set to a place, so the host sends a moved bed until it rests; the End carries its
// place and flags.
void CoastBed(void* bed) {
    if (coop::prop_drive_host::Coast(bed, "bed event", coop::prop_drive_host::CoastCause::Verb)) ++g_dev.bedsCoasted;
}

// The bed the sleeper's rest named, within reach of its body; null when it rested in none, or none of its class is that
// near.
void* SleptBed(int slot, const ue_wrap::FVector& body) {
    if (RED::Is(RED::Red::NearOff)) return ue_wrap::sleep::NearestBed(body);
    const std::wstring name = coop::sleep_sync::PeerLastBed(slot);
    if (name.empty()) {
        UE_LOGI("sleep_events: slot %d rested in no bed, so no bed moves", slot);
        return nullptr;
    }
    void* const bed = ue_wrap::sleep::NearestBedOfClass(name, body, kBedReachCm);
    if (!bed)
        UE_LOGI("sleep_events: slot %d rested in a %ls, and none stands within %.0f cm of its body, so no bed moves", slot,
                name.c_str(), kBedReachCm);
    return bed;
}

// bedEvent_C's woken for `slot`: the client sent 100 cm before the event's place and 80 up (the game's own offset), the
// bed it slept in moved to the event, and the event ended. The event's own woken cannot be run for the client: it moves
// the gamemode's `bed` and teleports getMainPlayer, both the host's own, and takes no subject. The order goes first:
// with none sent, nothing of the event is used up.
bool RunBedEvent(N::Session& s, int slot, void* ev) {
    ue_wrap::FVector at{}, body{};
    ue_wrap::FRotator rot{};
    void* const me = BodyOf(slot);
    if (!me || !ue_wrap::engine::TryGetActorLocation(ev, at) || !ue_wrap::engine::TryGetActorRotation(ev, rot) ||
        !ue_wrap::engine::TryGetActorLocation(me, body)) {
        UE_LOGW("sleep_events: slot %d woke first, but its body or the bed event's place does not read -- the event is kept",
                slot);
        return false;
    }
    const ue_wrap::FVector to{at.X, at.Y - 100.f, at.Z + 80.f};
    if (!coop::teleport_client::OrderToPose(s, slot, to, ue_wrap::FRotator{})) {
        UE_LOGW("sleep_events: slot %d woke first, but its order was not sent -- the bed event is kept", slot);
        return false;
    }
    void* const bed = SleptBed(slot, body);
    const bool moved = bed && SEA::MoveBed(bed, at, rot);
    if (moved && !RED::Is(RED::Red::PublishOff)) CoastBed(bed);
    ue_wrap::engine::DestroyActor(ev);
    UE_LOGI("sleep_events: slot %d woke first: the bed event ran for it (bed moved %d, sent to %.0f %.0f %.0f)", slot,
            moved ? 1 : 0, to.X, to.Y, to.Z);
    return true;
}

// event_arirTreehouseSleep_C's wokeup for `slot`: the client sent to the treehouse's pillow, and the event ended. As with
// the bed event, its own wokeup teleports getMainPlayer, the host's player, and takes no subject.
bool RunTreehouse(N::Session& s, int slot, void* ev) {
    ue_wrap::FVector to{};
    if (!SEA::TreehousePillowAt(to)) {
        UE_LOGW("sleep_events: slot %d woke first, but the treehouse's pillow does not read -- the event is kept", slot);
        return false;
    }
    if (!coop::teleport_client::OrderToPose(s, slot, to, ue_wrap::FRotator{})) {
        UE_LOGW("sleep_events: slot %d woke first, but its order was not sent -- the treehouse event is kept", slot);
        return false;
    }
    ue_wrap::engine::DestroyActor(ev);
    UE_LOGI("sleep_events: slot %d woke first: the treehouse event ran for it (sent to %.0f %.0f %.0f)", slot, to.X, to.Y,
            to.Z);
    return true;
}

// Every waiting wake event for a living sleeper's wake, the bed event first.
void RunWake(N::Session& s, int slot) {
    if (coop::players::Registry::Get().LifeOf(static_cast<uint8_t>(slot)) != coop::players::PuppetLife::Alive) {
        UE_LOGI("sleep_events: slot %d woke with no living body here -- any wake event stays", slot);
        return;
    }
    if (coop::level_visit::SlotBelow(slot) || coop::teleport_client::SubjectSeated(slot)) {
        UE_LOGI("sleep_events: slot %d woke in a visited map or a seat -- passed over, any wake event stays", slot);
        return;
    }
    if (void* const ev = SEA::FirstBedEvent())
        if (RunBedEvent(s, slot, ev)) ++g_dev.wakeEventsRun;
    if (void* const tv = SEA::FirstTreehouseSleep())
        if (RunTreehouse(s, slot, tv)) ++g_dev.wakeEventsRun;
}

// The sleep lane's state change, inside its receive: the wake is recorded and decided on at the next tick. The host's own
// wake is the game's own handler, which every event binds. Resting to Dreaming is no wake: the game's wakeup() before a
// nightmare would pull the sleeper out of the dream's start.
void OnPeerRest(int slot, N::SleepPeerState state) {
    if (slot < 1 || slot >= static_cast<int>(N::kMaxPeers)) return;
    const N::SleepPeerState was = g_last[slot];
    g_last[slot] = state;
    if (was != N::SleepPeerState::Resting || state != N::SleepPeerState::Awake || !HostSession()) return;
    g_woke[slot] = true;
    g_wakeOwed[slot] = coop::sleep_sync::PeerAlive(slot);
}

// gamemode.bed is still set here (it is nulled after the broadcast) and is null after a faint.
void OnBedWokenPost(const sg::Call&) {
    if (!HostSession() || RED::Is(RED::Red::WokenOff)) return;
    if (void* const bed = ue_wrap::sleep::Bed()) CoastBed(bed);
}

void RunOwedWakes(N::Session& s) {
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        if (!g_woke[slot]) continue;
        g_woke[slot] = false;
        ++g_dev.wakesJudged;
        if (!g_wakeOwed[slot]) continue;  // a death or a leave
        g_wakeOwed[slot] = false;
        ++g_dev.wakesOwed;
        if (Off()) {
            UE_LOGI("sleep_events: slot %d woke; no wake event runs for it [dev red sleep_events_off]", slot);
            continue;
        }
        RunWake(s, slot);
    }
}

// ---- the dreamer (HOST sends and judges, CLIENT holds) ----
bool g_dirty = false;         // HOST: a dreamer's BeginPlay or Destroyed ran since the last send
N::DreamerPayload g_sent{};   // HOST: [dev red gone_off] the last state broadcast, which that arm compares with
N::DreamerPayload g_held{};   // CLIENT: the host's dreamer

N::DreamerPayload ReadState() {
    N::DreamerPayload p{};
    SEA::Dreamer d;
    if (!SEA::FirstDreamer(d)) return p;
    std::string name(d.dream.begin(), d.dream.end());  // a class name is ASCII
    if (name.empty() || name.size() > sizeof(p.dream.data)) return p;
    p.waiting = 1;
    p.day = d.day;
    p.dream.len = static_cast<uint8_t>(name.size());
    std::memcpy(p.dream.data, name.data(), name.size());
    return p;
}

void SendState(N::Session& s, const N::DreamerPayload& p, int toSlot) {
    if (toSlot < 0) s.SendReliable(N::ReliableKind::DreamerState, &p, sizeof(p));
    else s.SendReliableToSlot(toSlot, N::ReliableKind::DreamerState, &p, sizeof(p));
}

void OnDreamerPost(const sg::Call&) {
    if (HostSession()) g_dirty = true;
}

// Every begin or end is sent, unchanged state or not: what a joiner was told at its world-ready is not remembered here,
// and a dreamer born with no guest connected was never told. A game holds a few such edges in all.
void SendDreamer(N::Session& s) {
    g_dirty = false;
    ++g_dev.dreamerEdges;
    if (Off()) return;
    const N::DreamerPayload now = ReadState();
    if (RED::Is(RED::Red::GoneOff)) {
        if (std::memcmp(&now, &g_sent, sizeof(now)) == 0) return;
        g_sent = now;
    }
    SendState(s, now, -1);
    UE_LOGI("sleep_events: the host's dreamer %s -- every client told", now.waiting ? "waits" : "is gone");
}

// ---- the claims (HOST) ----
enum class Why : uint8_t { Dead, Awake, Gone, NotYet, QueueFull };
const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:      return "the sender's player is dead";
    case Why::Awake:     return "the sender is awake: no nightmare of its own";
    case Why::Gone:      return "no dreamer of that dream waits on the host";
    case Why::NotYet:    return "the dreamer's day has not come";
    case Why::QueueFull: return "the sender's queue is full";
    }
    return "?";
}

struct Slot {
    N::IntentQueue<N::DreamerPayload> queue;
    bool waitSaid = false;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_refusals{"sleep_events"};

void Refuse(N::Session& s, uint8_t slot, Why why) {
    ++g_dev.claimsRefused;
    g_refusals.Note(slot, WhyName(why), N::RefusalTally::Clock::now());
    SendState(s, ReadState(), slot);  // the asker is answered with the host's dreamer
}

// One claim, judged and run, or left at the head while the host has no body for the sender (a mid-join window).
bool Execute(N::Session& s, const N::DreamerPayload& p, uint8_t slot) {
    const coop::players::PuppetLife life = coop::players::Registry::Get().LifeOf(slot);
    if (life == coop::players::PuppetLife::None) {
        if (!g_slots[slot].waitSaid) {
            g_slots[slot].waitSaid = true;
            UE_LOGI("sleep_events: slot %u's claim waits: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    SEA::Dreamer d;
    const bool waits = SEA::FirstDreamer(d);
    const std::wstring asked(p.dream.data, p.dream.data + p.dream.len);
    const bool judged = !RED::Is(RED::Red::JudgeOff);
    if (judged) {
        if (life == coop::players::PuppetLife::Dead) return Refuse(s, slot, Why::Dead), true;
        if (coop::sleep_sync::PeerState(slot) == N::SleepPeerState::Awake) return Refuse(s, slot, Why::Awake), true;
        if (!waits || d.dream != asked) return Refuse(s, slot, Why::Gone), true;
        int32_t hour = 0, minute = 0, day = 0;
        if (!ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day) || day < d.day) return Refuse(s, slot, Why::NotYet), true;
    } else if (!waits) {
        return Refuse(s, slot, Why::Gone), true;
    }
    ++g_dev.claimsTaken;
    UE_LOGI("sleep_events: slot %u's nightmare took the dream %ls -- the host's dreamer ends (ended=%d)%s",
            static_cast<unsigned>(slot), d.dream.c_str(), ue_wrap::engine::DestroyActor(d.actor) ? 1 : 0,
            judged ? "" : " [dev red sleep_events_judge_off]");
    return true;
}

void ServeClaims(N::Session& s) {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kClaimBudget, coop::active_drive::NowMs, [&](const N::DreamerPayload& p) {
            if (!Execute(s, p, slot)) return N::Served::Wait;
            sl.waitSaid = false;
            return N::Served::Done;
        });
    }
    g_refusals.Flush(N::RefusalTally::Clock::now());
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_subscribed = false;
    if (!s_subscribed) {
        s_subscribed = true;
        coop::sleep_sync::SubscribePeerRest(&OnPeerRest);
    }
    if (!g_watched)
        g_watched = sg::WatchName(kRowDreamerBegin, kTagDreamer, nullptr, &OnDreamerPost) &&
                    sg::WatchName(kRowDreamerGone, kTagDreamer, nullptr, &OnDreamerPost) &&
                    sg::WatchName(kRowBedWoken, kTagBedWoken, nullptr, &OnBedWokenPost);
}

void Tick(N::Session& session) {
    if (!g_watched) Install(&session);
    if (!g_liveSaid && sg::NameWatchLive(kRowDreamerBegin, kTagDreamer) && sg::NameWatchLive(kRowDreamerGone, kTagDreamer) &&
        sg::NameWatchLive(kRowBedWoken, kTagBedWoken)) {
        g_liveSaid = true;
        UE_LOGI("sleep_events: the gate is live: a dreamer's BeginPlay and Destroyed, a bed event's wake");
    }
    N::Session* const s = HostSession();
    if (!s) return;
    RunOwedWakes(*s);
    if (g_dirty) SendDreamer(*s);
    ServeClaims(*s);
}

void OnDreamerState(const N::DreamerPayload& p) {
    g_held = p;
    UE_LOGI("sleep_events: the host's dreamer %s", p.waiting ? "waits: this player's next nightmare is its dream" : "is gone");
}

void OnDreamerClaim(const N::DreamerPayload& p, uint8_t senderSlot) {
    N::Session* const s = HostSession();
    if (!s || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    ++g_dev.claimsReceived;
    if (Off()) return;
    N::DreamerPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending)) Refuse(*s, senderSlot, Why::QueueFull);
}

void QueueConnectBroadcastForSlot(int slot) {
    N::Session* const s = HostSession();
    if (!s || slot < 1 || slot >= static_cast<int>(N::kMaxPeers) || Off()) return;
    if (RED::Is(RED::Red::JoinOff)) {
        UE_LOGI("sleep_events: slot %d's join cut sends no dreamer [dev red sleep_events_join_off]", slot);
        return;
    }
    SendState(*s, ReadState(), slot);
}

// The dream is this player's own screen: the nightmare runs here, and only the dreamer's end is shared. So the class is
// handed to the nightmare at once and the claim follows it. A refused claim (another client took the dreamer first, or the
// day had not come on the host) leaves this player's dream as it ran, and the host's answer only clears what it holds.
void* TakeWaitingDream() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != N::Role::Client || !g_held.waiting || Off()) return nullptr;
    int32_t hour = 0, minute = 0, day = 0;
    if (!ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day) || day < g_held.day) {
        UE_LOGI("sleep_events: a dreamer waits for day %d, not yet come -- the game picks the dream", g_held.day);
        return nullptr;
    }
    const std::wstring name(g_held.dream.data, g_held.dream.data + g_held.dream.len);
    void* const cls = ue_wrap::reflection::FindClass(name.c_str());
    if (!cls) {
        UE_LOGW("sleep_events: a dreamer waits, but its dream %ls is not loaded here -- the game picks the dream", name.c_str());
        return nullptr;
    }
    void* const dreams = ue_wrap::reflection::FindClass(L"dreamBase_C");
    if (!dreams || !ue_wrap::reflection::IsDescendantOfAny(cls, &dreams, 1)) {
        UE_LOGW("sleep_events: the host's dreamer names %ls, which is no dream -- the game picks the dream", name.c_str());
        return nullptr;
    }
    N::DreamerPayload claim = g_held;
    s->SendReliable(N::ReliableKind::DreamerClaim, &claim, sizeof(claim));
    g_held = N::DreamerPayload{};
    ++g_dev.dreamsClaimed;
    UE_LOGI("sleep_events: this player's nightmare is the host's waiting dream %ls -- claimed", name.c_str());
    return cls;
}

DevCounts DevRead() {
    DevCounts c = g_dev;
    c.waitingHere = g_held.waiting != 0;
    return c;
}

void OnDisconnect() {
    for (auto& st : g_last) st = N::SleepPeerState::Awake;
    for (bool& w : g_woke) w = false;
    for (bool& w : g_wakeOwed) w = false;
    g_held = N::DreamerPayload{};
    g_sent = N::DreamerPayload{};
    g_dirty = false;
    g_refusals.Clear();
}

}  // namespace coop::sleep_events
