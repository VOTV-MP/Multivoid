// coop/world/bed_fire.cpp -- see coop/world/bed_fire.h.

#include "coop/world/bed_fire.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/player/sleep_sync.h"
#include "coop/props/active_drive.h"    // NowMs
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/ground_fire.h"
#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

namespace coop::bed_fire {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// fire_C's begin play adds its flammable component and lights it: a client's cigarette fire is refused there.
UE_FACT_FN(kRowFireBeginPlay, "bed_fire", L"fire_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagFire = 0x42464952;  // 'BFIR'

constexpr float kReachCm = 600.f;          // the asker's body to its bed: the bed it slept in, and some slack
constexpr uint64_t kWokeMs = 5000;         // a wake this recent still counts as the rest the cigarette's roll woke
constexpr float kFuel = 15.f;              // cig_C's own values: its fuel, its height over the bed and its margin
constexpr float kAboveCm = 15.f;
constexpr float kMarginCm = 100.f, kHeightCm = 50.f;
// One cigarette makes one fire, once: a sender's honest rate is a fire in minutes.
constexpr N::IntentBudget kAskBudget{2.0f, 0.2f};
constexpr size_t kMaxPending = 2;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
DevCounts g_dev;

bool Off() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::bed_fire_off);
    return off;
}
bool JudgeOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::bed_fire_judge_off);
    return off;
}

// ---- the client's own fires ----
struct Seen {
    void* actor;
    int32_t idx;
};
std::mutex g_seenMx;
std::vector<Seen> g_seen;

bool IsSeen(void* actor) {
    std::lock_guard<std::mutex> lk(g_seenMx);
    return std::any_of(g_seen.begin(), g_seen.end(), [actor](const Seen& s) { return s.actor == actor; });
}

// CLIENT: the fire's begin play. One of this client's cigarette fires is cancelled, so it never burns; the red keeps it.
sg::Verdict OnFireBeginPlayPre(const sg::Call& c) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Client || !c.object || Off() || !IsSeen(c.object)) return sg::Verdict::Run;
    ++g_dev.refusedBirth;
    return sg::Verdict::Cancel;
}

void AskAndEnd(N::Session& s) {
    std::vector<Seen> seen;
    {
        std::lock_guard<std::mutex> lk(g_seenMx);
        if (g_seen.empty()) return;
        seen.swap(g_seen);
    }
    for (const Seen& e : seen) {
        if (!e.actor || !R::IsLiveByIndex(e.actor, e.idx) || coop::world_actor_sync::IsMirroredActor(e.actor)) continue;
        if (Off()) {
            ++g_dev.kept;
            UE_LOGI("bed_fire: this client's cigarette fire stays its own [dev red bed_fire_off]");
            continue;
        }
        N::FireAskPayload p{};
        const bool sent = s.connected() && s.SendReliable(N::ReliableKind::FireAsk, &p, sizeof(p));
        if (sent) ++g_dev.asked;
        ue_wrap::engine::DestroyActor(e.actor);
        UE_LOGI("bed_fire: this client's cigarette fire ended here (%s) and %s",
                sg::NameWatchLive(kRowFireBeginPlay, kTagFire) ? "refused at its birth" : "it burned a tick: no birth watch",
                sent ? "asked of the host" : "not asked (the session refused the send)");
    }
}

// ---- the host's judge ----
enum class Why : uint8_t { Dead, NotRested, NoBed, OutOfReach, NoSpawn, QueueFull };
const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:       return "the sender's player is dead";
    case Why::NotRested:  return "the sender was not resting";
    case Why::NoBed:      return "no bed stands near the sender";
    case Why::OutOfReach: return "the sender's bed is out of its reach";
    case Why::NoSpawn:    return "the fire did not spawn on the host";
    case Why::QueueFull:  return "the sender's queue is full";
    }
    return "?";
}

struct Slot {
    N::IntentQueue<N::FireAskPayload> queue;
    bool waitSaid = false;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_refusals{"bed_fire"};
uint64_t g_wokeAt[N::kMaxPeers] = {};   // HOST: each client's last wake from rest, by the sleep lane's state change

// The sleep lane's state change, inside its receive: a wake is stamped.
void OnPeerRest(int slot, N::SleepPeerState state) {
    if (slot >= 1 && slot < static_cast<int>(N::kMaxPeers) && state == N::SleepPeerState::Awake)
        g_wokeAt[slot] = coop::active_drive::NowMs();
}

bool RestedLately(uint8_t slot) {
    if (coop::sleep_sync::PeerState(slot) != N::SleepPeerState::Awake) return true;
    return g_wokeAt[slot] != 0 && coop::active_drive::NowMs() - g_wokeAt[slot] <= kWokeMs;
}

void Refuse(uint8_t slot, Why why) {
    ++g_dev.refused;
    g_refusals.Note(slot, WhyName(why), N::RefusalTally::Clock::now());
}

void* BodyOf(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// One ask, judged and run, or left at its head while the host has no body for the sender (a mid-join window). A refused
// asker is told nothing: its own fire was refused at its birth, so no fire is the host's state it already shows.
bool Execute(N::Session& s, uint8_t slot) {
    const auto token = coop::element::IntentTarget::ForClientIntent(s, slot, kReachCm);
    void* const body = BodyOf(slot);
    ue_wrap::FVector at{};
    if (!token.HasBody() || !body || !ue_wrap::engine::TryGetActorLocation(body, at)) {
        if (!g_slots[slot].waitSaid) {
            g_slots[slot].waitSaid = true;
            UE_LOGI("bed_fire: slot %u's fire ask waits: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    if (!JudgeOff()) {
        if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) return Refuse(slot, Why::Dead), true;
        if (!RestedLately(slot)) return Refuse(slot, Why::NotRested), true;
    }
    // The host's own bed for the sender: the one nearest its body, as the gamemode's `bed` is the one its player slept in.
    void* const bed = ue_wrap::sleep::NearestBed(at);
    ue_wrap::FVector bedAt{}, origin{}, ext{};
    if (!bed || !ue_wrap::engine::TryGetActorLocation(bed, bedAt) || !ue_wrap::engine::GetActorBounds(bed, false, origin, ext))
        return Refuse(slot, Why::NoBed), true;
    if (!JudgeOff() && token.Authorize(bed).outcome != coop::element::IntentOutcome::Ok) return Refuse(slot, Why::OutOfReach), true;
    const ue_wrap::FVector fireAt{bedAt.X, bedAt.Y, bedAt.Z + kAboveCm};
    void* const fire = ue_wrap::ground_fire::Spawn(fireAt, kFuel, ue_wrap::FVector{ext.X + kMarginCm, ext.Y + kMarginCm, kHeightCm});
    if (!fire) return Refuse(slot, Why::NoSpawn), true;
    const unsigned eid = coop::world_actor_sync::HostEnrollExSpawn(fire);
    ++g_dev.started;
    UE_LOGI("bed_fire: slot %u's cigarette fire started on its bed at %.0f %.0f %.0f (element %u)%s", static_cast<unsigned>(slot),
            fireAt.X, fireAt.Y, fireAt.Z, eid, JudgeOff() ? " [dev red bed_fire_judge_off]" : "");
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_subscribed = false;
    if (!s_subscribed) {
        s_subscribed = true;
        coop::sleep_sync::SubscribePeerRest(&OnPeerRest);
    }
    if (!g_watchTried) {
        g_watchTried = true;
        if (!sg::WatchName(kRowFireBeginPlay, kTagFire, &OnFireBeginPlayPre, nullptr)) UE_LOGE("bed_fire: the fire's begin-play watch was refused -- a client's cigarette fire burns a tick");
    }
}

void OnClientSpawn(void* src, void* spawned) {
    if (!src || !spawned) return;
    void* const srcCls = R::ClassOf(src);
    void* const cls = R::ClassOf(spawned);
    if (!srcCls || !cls || !R::NameEquals(R::NameOf(srcCls), L"cig_C") || !R::NameEquals(R::NameOf(cls), L"fire_C")) return;
    std::lock_guard<std::mutex> lk(g_seenMx);
    if (g_seen.size() < 8) g_seen.push_back({spawned, R::InternalIndexOf(spawned)});
}

void Tick(N::Session& session) {
    if (session.role() == N::Role::Client) return AskAndEnd(session);
    if (session.role() != N::Role::Host) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kAskBudget, coop::active_drive::NowMs, [&](const N::FireAskPayload&) {
            if (!Execute(session, slot)) return N::Served::Wait;
            sl.waitSaid = false;
            return N::Served::Done;
        });
    }
    g_refusals.Flush(N::RefusalTally::Clock::now());
}

void OnAsk(const N::FireAskPayload& p, uint8_t senderSlot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Host || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    ++g_dev.received;
    N::FireAskPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending)) Refuse(senderSlot, Why::QueueFull);
}

DevCounts DevRead() { return g_dev; }

void OnDisconnect() {
    {
        std::lock_guard<std::mutex> lk(g_seenMx);
        g_seen.clear();
    }
    for (uint64_t& w : g_wokeAt) w = 0;
    g_refusals.Clear();
}

}  // namespace coop::bed_fire
