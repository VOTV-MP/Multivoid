// coop/shots/shot_judge.cpp -- see coop/shots/shot_judge.h.

#include "coop/shots/shot_judge.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/hit_target_creature.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/peer_lag.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_history.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_judge.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/hit_target_prop.h"
#include "coop/shots/shot_ring.h"
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_wire.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/game_mode.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <deque>
#include <utility>

namespace coop::shots::judge {
namespace {

namespace PL = coop::net::peer_lag;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
using coop::net::Served;
using ue_wrap::FVector;

// The queue of one slot, and how many heads the tick serves of it.
constexpr size_t kQueueCap     = 64;
constexpr int    kServePerTick = 8;

// A gun held this long before its report counts as in the hand: the hand lane's applied history trails the client's own
// hand by the lane's pace, so an honest switch-then-shoot is judged against it.
constexpr uint64_t kHolderWindowMs = 2000;

// How far past a flying shot's speed times its time a hit may lie, on top of the round trip (the rocket judge's slack).
constexpr float kFlightReachSlackCm = 500.0f;

// A trace this short has no direction to hold against the aim.
constexpr float kMinConeCm = 1.0f;

constexpr float kDegToRad = 3.14159265358979f / 180.0f;

// What the log says of a slot and a world: the first kSaidCap lines of each kind, then the totals at the world's end.
enum Log : int { kJudged, kRefused, kApplied, kEntryRefused, kLogKinds };
constexpr uint32_t kSaidCap = 20;

static_assert(coop::net::kShotHitMaxHits >= coop::net::kShotReportMaxHits, "an Item holds either message's entries");

// One queued message: a report (its place, aim and end, and its first entries) or a ShotHit (its entries alone).
struct Item {
    bool                       isReport = false;
    uint16_t                   seq      = 0;
    uint8_t                    row      = 0;
    uint8_t                    nHits    = 0;
    float                      origin[3] = {};
    float                      dir[3]    = {};
    float                      end[3]    = {};
    coop::net::ShotHitEntry    hits[coop::net::kShotHitMaxHits] = {};
    uint64_t                   recvMs   = 0;
};

struct SlotState {
    std::deque<Item>         queue;
    ring::Ring               ring;
    coop::net::IntentBucket  buckets[kRowCount];
    uint32_t                 said[kLogKinds]  = {};
    uint32_t                 total[kLogKinds] = {};
};

coop::roster_ledger::PerSlotState<SlotState> g_slots;
std::atomic<coop::net::Session*>             g_session{nullptr};

coop::net::Session* SessionPtr() { return g_session.load(std::memory_order_acquire); }

// ---- the red arms ------------------------------------------------------------------------------------------------

// Developer red arms, each turning one rule off and nothing else (config_registry_rows_dev_shots.inc).
bool RefusedKeyOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_refused_key_off);
    return s;
}
bool HolderOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_holder_off);
    return s;
}
bool HitsLeftOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_hitsleft_off);
    return s;
}

// ---- the log -----------------------------------------------------------------------------------------------------

// Counts one event of `kind`; true while the slot's world still has lines to say.
bool Allow(SlotState& st, Log kind) {
    ++st.total[kind];
    if (st.said[kind] >= kSaidCap) return false;
    ++st.said[kind];
    return true;
}

void SayRefused(uint8_t slot, SlotState& st, uint16_t seq, const char* why) {
    if (Allow(st, kRefused))
        UE_LOGI("shots: refused slot=%u seq=%u reason=%s", static_cast<unsigned>(slot), static_cast<unsigned>(seq), why);
}

// ---- reads of the world ------------------------------------------------------------------------------------------

float RttMs(uint8_t slot) {
    coop::net::Session* s = SessionPtr();
    const int rtt = s ? s->rttMsForSlot(slot) : -1;
    const float ms = rtt < 0 ? PL::kUnmeasuredRttMs : static_cast<float>(rtt);
    return ms > PL::kMaxRttMs ? PL::kMaxRttMs : ms;
}

// The slot's puppet's location, or false when it has none to read.
bool PuppetLocation(uint8_t slot, FVector& loc) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() && rp->GetActor() && rp->TryGetLocation(loc);
}

bool GunHeld(uint8_t slot, const Row& row, uint64_t recvMs) {
    // A gun's subclass is the gun; the drill's red (held_class_exact) asks the exact class.
    return coop::hand_item::HeldClassExactForDrill()
               ? coop::hand_history::HeldWithin(slot, row.heldClass, kHolderWindowMs, recvMs)
               : coop::hand_history::HeldWithinMatching(slot, &coop::hand_item::ClassNameIsA, row.heldClass,
                                                        kHolderWindowMs, recvMs);
}

float Dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

float Length3(const float v[3]) { return std::sqrt(Dot3(v, v)); }

// Whether the vector `to` (from the shot's origin) lies within the row's cone of the shot's aim `dir`. A NaN fails.
bool WithinCone(const Row& row, const float dir[3], const float to[3]) {
    const float len = Length3(to);
    if (len <= kMinConeCm) return true;
    const float cosCone = std::cos(row.coneDeg * kDegToRad);
    return Dot3(dir, to) / (Length3(dir) * len) >= cosCone;
}

// ---- a report ----------------------------------------------------------------------------------------------------

// The reason a report is refused, or null when it passes. `wait` is set, with null returned, when the gun the hand lane
// still owes is the only thing missing. `car` is the row's car when the slot sits in it.
const char* CheckReport(uint8_t slot, SlotState& st, const Row& row, const Item& it, uint64_t now, bool& wait,
                        void*& car) {
    const char* why = nullptr;
    if (!coop::hit_judge::SlotAlive(slot, why)) return why;
    if (!HolderOff()) {
        if (row.seat) {
            // The witch car has no hand: the slot must sit in a car of exactly the row's class.
            car = coop::atv_sync::ActorSeatedBy(slot);
            if (!car || ::_wcsicmp(R::ClassNameOf(car).c_str(), row.heldClass) != 0) return "not seated";
        } else if (!GunHeld(slot, row, it.recvMs)) {
            if (coop::hand_item::HandStateOwed(slot)) {
                wait = true;
                return nullptr;
            }
            return "gun not held";
        }
    }
    if (row.fungunRule && !ue_wrap::game_mode::FungunHoldAllowed()) return "fungun rule";
    if (st.ring.Find(it.seq)) return "duplicate shot";

    // The origin lies within the row's reach of the shooter, or of its car, widened by the speed it moves in a round trip.
    FVector anchor{};
    if (car ? !E::TryGetActorLocation(car, anchor) : !PuppetLocation(slot, anchor)) return "no puppet";
    const float speed = car ? PL::kMaxCarSpeedCmS : PL::kMaxPlayerSpeedCmS;
    if (!(PL::Dist(anchor, it.origin) <= PL::Slack(speed, RttMs(slot), row.reachCm))) return "origin out of reach";

    // A launcher's end is a direction hint, its flight the blast's to judge; a trace's and a bolt's end lies within the
    // row's range, a direction of the legal length being as long as the boundary lets one be.
    if (row.kind != Kind::Launcher) {
        const float to[3] = {it.end[0] - it.origin[0], it.end[1] - it.origin[1], it.end[2] - it.origin[2]};
        if (!(Length3(to) <= row.rangeCm * kDirMaxLen)) return "end out of range";
        if (row.kind == Kind::Hitscan && !WithinCone(row, it.dir, to)) return "end off the aim";
    }

    const coop::net::IntentBudget budget{static_cast<float>(row.burst), row.RefillPerS()};
    if (!st.buckets[RowIndex(row)].Take(budget, now)) return "rate";
    return nullptr;
}

// ---- an entry ----------------------------------------------------------------------------------------------------

// The reason entry `e` of the shot `sh` is refused, or null when it passes, with the target it names.
const char* CheckEntry(uint8_t slot, const Row& row, const ring::Entry& sh, const coop::net::ShotHitEntry& e,
                       uint64_t recvMs, void*& target, bool& isCreature) {
    if (sh.status == ring::Status::Refused && !RefusedKeyOff()) return "shot refused";
    if (ring::Expired(sh, recvMs)) return "shot expired";
    if (row.kind == Kind::Launcher) return "row carries no hits";
    if (!HitsLeftOff() && sh.hitsLeft < e.count) return "hits over the shot";

    target     = coop::hit_target_creature::HostTarget(e.targetEid);
    isCreature = target != nullptr;
    if (!target) target = coop::hit_target_prop::HostTarget(e.targetEid);
    if (!target) return "not a hit target";

    const FVector hitLoc{e.hitLoc[0], e.hitLoc[1], e.hitLoc[2]};
    const char*   why = nullptr;
    if (!coop::hit_judge::TargetNear(slot, target, hitLoc,
                                     isCreature ? coop::hit_judge::kTargetRadiusCm
                                                : coop::hit_target_prop::kPropTargetRadiusCm,
                                     why))
        return why;

    const float to[3] = {e.hitLoc[0] - sh.origin[0], e.hitLoc[1] - sh.origin[1], e.hitLoc[2] - sh.origin[2]};
    if (row.kind == Kind::Hitscan) {
        if (!(Length3(to) <= row.rangeCm * kDirMaxLen)) return "hit out of range";
        if (!WithinCone(row, sh.dir, to)) return "hit off the aim";
        const FVector origin{sh.origin[0], sh.origin[1], sh.origin[2]};
        if (!coop::hit_judge::LineOfSight(slot, origin, hitLoc, target, why)) return why;
        return nullptr;
    }
    // A shot actor: the hit lies within what its speed covered since the report, capped at the row's flight, plus a round
    // trip and the retransmit slack, as the rocket judge's reach is. A bolt arcs, so there is no sight to hold it to.
    uint64_t elapsedMs = recvMs > sh.judgedAtMs ? recvMs - sh.judgedAtMs : 0;
    if (elapsedMs > row.maxLifeMs) elapsedMs = row.maxLifeMs;
    const float reach = PL::Slack(row.speedCmS, RttMs(slot), kFlightReachSlackCm) +
                        row.speedCmS * (static_cast<float>(elapsedMs) + PL::kRetransmitSlackMs) / 1000.0f;
    if (!(Length3(to) <= reach)) return "hit out of flight reach";
    return nullptr;
}

void RefuseEntry(uint8_t slot, SlotState& st, uint16_t seq, const coop::net::ShotHitEntry& e, const char* why,
                 bool prop = false) {
    // A hit at a prop ran on the shooter's copy (it carries the swing it minted): the host's own pose converges it.
    if (prop || e.propSeq != 0) coop::hit_target_prop::OnRefused(e.targetEid);
    if (Allow(st, kEntryRefused))
        UE_LOGI("shots: entry refused slot=%u seq=%u reason=%s", static_cast<unsigned>(slot),
                static_cast<unsigned>(seq), why);
}

// An entry that passed: the hit lane's own applier, with the damage per hit the row's cap cuts. A creature takes one
// call per hit counted, as the game made them (its pain cue plays per call); one that dies mid-loop ends the loop, which
// is the game's own course and not a refusal. A prop is elected its swinger once.
void ApplyEntry(uint8_t slot, SlotState& st, const Row& row, ring::Entry& sh, const coop::net::ShotHitEntry& e,
                bool isCreature) {
    sh.hitsLeft = sh.hitsLeft > e.count ? static_cast<uint8_t>(sh.hitsLeft - e.count) : uint8_t{0};

    const float count  = static_cast<float>(e.count);
    float       perHit = e.damage / count;
    if (perHit > row.damageCap) perHit = row.damageCap;

    coop::net::HitIntentPayload p{};
    p.targetEid = e.targetEid;
    p.verb      = coop::net::kHitVerbAddDamage;
    p.seq       = e.propSeq;
    p.damage    = perHit;
    for (int i = 0; i < 3; ++i) {
        p.hitLoc[i] = e.hitLoc[i];
        p.impact[i] = e.impact[i] / count;
    }

    uint32_t done = 0;
    if (isCreature) {
        for (uint8_t i = 0; i < e.count; ++i) {
            if (!coop::hit_target_creature::HostApply(e.targetEid, p)) break;
            ++done;
            if (!coop::hit_target_creature::HostTarget(e.targetEid)) break;   // it died: no more calls
        }
        if (done == 0) return RefuseEntry(slot, st, sh.seq, e, "addDamage did not run");
    } else {
        p.damage = perHit * count;
        const char* why = nullptr;
        if (!coop::hit_target_prop::HostApply(e.targetEid, slot, p, why))
            return RefuseEntry(slot, st, sh.seq, e, why, /*prop=*/true);
        done = e.count;
    }
    if (Allow(st, kApplied))
        UE_LOGI("shots: entry applied slot=%u seq=%u target=%u count=%u damage=%.1f", static_cast<unsigned>(slot),
                static_cast<unsigned>(sh.seq), static_cast<unsigned>(e.targetEid), static_cast<unsigned>(done),
                static_cast<double>(perHit * static_cast<float>(done)));
}

void ApplyEntries(uint8_t slot, SlotState& st, const Row& row, ring::Entry& sh, const coop::net::ShotHitEntry* hits,
                  uint8_t n, uint64_t recvMs) {
    for (uint8_t i = 0; i < n; ++i) {
        void* target     = nullptr;
        bool  isCreature = false;
        if (const char* why = CheckEntry(slot, row, sh, hits[i], recvMs, target, isCreature))
            RefuseEntry(slot, st, sh.seq, hits[i], why);
        else
            ApplyEntry(slot, st, row, sh, hits[i], isCreature);
    }
}

// ---- the queue ---------------------------------------------------------------------------------------------------

Served ServeReport(uint8_t slot, SlotState& st, const Item& it) {
    const Row* row = FindRow(it.row);
    if (!row) return Served::Done;   // the receive boundary passed only rows of the table
    coop::net::Session* s = SessionPtr();
    if (!s || !s->IsSlotWorldReady(slot)) {
        SayRefused(slot, st, it.seq, "slot not world-ready");
        return Served::Done;
    }
    const uint64_t now  = coop::net::NowMs();
    bool           wait = false;
    void*          car  = nullptr;
    const char*    why  = CheckReport(slot, st, *row, it, now, wait, car);
    if (wait) return Served::Wait;

    ring::Entry e;
    e.seq        = it.seq;
    e.row        = it.row;
    e.hitsLeft   = row->hitsPerShot;
    e.judgedAtMs = it.recvMs;
    for (int i = 0; i < 3; ++i) {
        e.origin[i] = it.origin[i];
        e.dir[i]    = it.dir[i];
        e.end[i]    = it.end[i];
    }
    if (why) {
        // A refused shot is kept, so a hit that names it is refused as that shot's; a seq already in the ring is not
        // overwritten.
        if (!st.ring.Find(it.seq)) {
            e.status = ring::Status::Refused;
            st.ring.Add(e, now);
        }
        SayRefused(slot, st, it.seq, why);
        for (uint8_t i = 0; i < it.nHits; ++i)
            if (it.hits[i].propSeq != 0) coop::hit_target_prop::OnRefused(it.hits[i].targetEid);
        return Served::Done;
    }
    ring::Entry& sh = st.ring.Add(e, now);
    if (Allow(st, kJudged))
        UE_LOGI("shots: judged slot=%u seq=%u row=%u", static_cast<unsigned>(slot), static_cast<unsigned>(it.seq),
                static_cast<unsigned>(it.row));
    ApplyEntries(slot, st, *row, sh, it.hits, it.nHits, it.recvMs);
    return Served::Done;
}

Served ServeHit(uint8_t slot, SlotState& st, const Item& it) {
    ring::Entry* sh = st.ring.Find(it.seq);
    const Row*   row = sh ? FindRow(sh->row) : nullptr;
    if (!sh || !row) {
        // Evicted, or never reported: nothing to judge the hits against.
        for (uint8_t i = 0; i < it.nHits; ++i) RefuseEntry(slot, st, it.seq, it.hits[i], "unknown shot");
        return Served::Done;
    }
    ApplyEntries(slot, st, *row, *sh, it.hits, it.nHits, it.recvMs);
    return Served::Done;
}

// A message reaches the queue only from a client slot that is world-ready, and only while the queue has room.
bool Enqueue(int slotIn, Item&& it) {
    if (slotIn < 1 || slotIn >= coop::roster_ledger::kMaxSlots) return false;
    const auto  slot = static_cast<uint8_t>(slotIn);
    SlotState&  st   = g_slots[slotIn];
    coop::net::Session* s = SessionPtr();
    if (!s || !s->IsSlotWorldReady(slot)) {
        SayRefused(slot, st, it.seq, "slot not world-ready");
        return false;
    }
    if (st.queue.size() >= kQueueCap) {
        SayRefused(slot, st, it.seq, "queue full");
        return false;
    }
    it.recvMs = coop::net::NowMs();
    st.queue.push_back(std::move(it));
    return true;
}

void Summarize(const char* when) {
    for (int slot = 1; slot < coop::roster_ledger::kMaxSlots; ++slot) {
        const SlotState& st = g_slots[slot];
        if (!st.total[kJudged] && !st.total[kRefused] && !st.total[kApplied] && !st.total[kEntryRefused]) continue;
        UE_LOGI("shots: judge %s slot=%d judged=%u refused=%u entries_applied=%u entries_refused=%u", when, slot,
                static_cast<unsigned>(st.total[kJudged]), static_cast<unsigned>(st.total[kRefused]),
                static_cast<unsigned>(st.total[kApplied]), static_cast<unsigned>(st.total[kEntryRefused]));
    }
}

void ClearAll() {
    for (int i = 0; i < g_slots.size(); ++i) g_slots[i] = SlotState{};
}

}  // namespace

void Install(coop::net::Session* s) { g_session.store(s, std::memory_order_release); }

void OnReport(int slot, const coop::net::ShotReportPayload& p) {
    Item it;
    it.isReport = true;
    it.seq      = p.shotSeq;
    it.row      = p.row;
    it.nHits    = p.nHits;
    for (int i = 0; i < 3; ++i) {
        it.origin[i] = p.origin[i];
        it.dir[i]    = p.dir[i];
        it.end[i]    = p.end[i];
    }
    for (uint8_t i = 0; i < p.nHits; ++i) it.hits[i] = p.hits[i];
    Enqueue(slot, std::move(it));
}

void OnHit(int slot, const coop::net::ShotHitPayload& p) {
    Item it;
    it.seq   = p.shotSeq;
    it.nHits = p.nHits;
    for (uint8_t i = 0; i < p.nHits; ++i) it.hits[i] = p.hits[i];
    Enqueue(slot, std::move(it));
}

void Tick() {
    coop::net::Session* s = SessionPtr();
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    for (int slot = 1; slot < coop::roster_ledger::kMaxSlots; ++slot) {
        SlotState& st = g_slots[slot];
        for (int n = 0; n < kServePerTick && !st.queue.empty(); ++n) {
            const Item it = st.queue.front();
            const auto id = static_cast<uint8_t>(slot);
            const Served r = it.isReport ? ServeReport(id, st, it) : ServeHit(id, st, it);
            if (r == Served::Wait) break;
            st.queue.pop_front();
        }
    }
}

void OnWorldChange() {
    Summarize("world end");
    ClearAll();
}

void OnDisconnect() {
    Summarize("session end");
    ClearAll();
}

}  // namespace coop::shots::judge
