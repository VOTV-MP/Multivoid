// coop/shots/shot_judge.cpp -- see coop/shots/shot_judge.h.

#include "coop/shots/shot_judge.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/hit_target_creature.h"
#include "coop/dev/rpg_hardening_drill.h"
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
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/hit_target_prop.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_cue.h"
#include "coop/shots/rpg_sync.h"
#include "coop/shots/shot_hosted.h"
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

// The rings are read for expired entries on every thirtieth tick of the host.
constexpr uint32_t kExpiryEveryTicks = 30;
uint32_t           g_expiryTick      = 0;

// A gun held this long before its report counts as in the hand: the hand lane's applied history trails the client's own
// hand by the lane's pace, so an honest switch-then-shoot is judged against it.
constexpr uint64_t kHolderWindowMs = 2000;

// How far past a flying shot's speed times its time a hit may lie, on top of the round trip: the sum of a creature's body
// radius (300 cm, hit_judge::kTargetRadiusCm: the struck point is on the body, the reach is measured to the shot's own
// line) and one tick's travel of the fastest rocket (10000 cm/s over 1/60 s, 167 cm), 467 cm rounded up to 500. It is the
// number the explosion request judge allows a rocket (explosion_request_host.cpp, kRocketReachSlackCm), so the two judges
// of a flying shot agree. The shot's own travel is the reach's time terms (the round trip and the retransmit slack).
constexpr float kFlightReachSlackCm = 500.0f;

// A trace this short has no direction to hold against the aim: 1 cm, the floor hit_judge keeps for the same test
// (kFacingMinCm). Under a centimetre a vector is the rounding of the coordinates the wire carries, not a direction.
constexpr float kMinConeCm = 1.0f;

constexpr float kDegToRad = 3.14159265358979f / 180.0f;

// What the log says of a slot and a world: the first kSaidCap lines of each kind, then the totals at the world's end.
enum Log : int { kJudged, kRefused, kApplied, kEntryRefused, kRetired, kRpgEnvelope, kLogKinds };
constexpr uint32_t kSaidCap = 20;

// A refused hosted report plays the deny sound for its asker at most this often: the sound is an engine call and a send, and a
// flood of refused reports must stay one cheap refusal each.
constexpr uint64_t kDenyEveryMs = 500;

static_assert(coop::net::kShotHitMaxHits >= coop::net::kShotReportMaxHits, "an Item holds either message's entries");

// The puppet's eye and its newest streamed aim as the host held them when the message arrived: a hitscan shot is judged
// against the pose it was made at, not the pose of the tick that serves it (hit_intent's Queued holds the same pair).
struct Look {
    bool    have = false;
    FVector eye{};
    FVector aim{};
};

// One queued message: a report (its place, aim and end, and its first entries), a ShotHit (its entries alone) or a RETIRE
// (a ShotHit with the retire flag and no entries).
struct Item {
    bool                       isReport = false;
    bool                       retire   = false;
    uint16_t                   seq      = 0;
    uint8_t                    row      = 0;
    uint8_t                    nHits    = 0;
    float                      origin[3] = {};
    float                      dir[3]    = {};
    float                      end[3]    = {};
    coop::net::ShotHitEntry    hits[coop::net::kShotHitMaxHits] = {};
    uint64_t                   recvMs   = 0;
    Look                       look;
};

struct SlotState {
    std::deque<Item>         queue;
    ring::Ring               ring;
    coop::net::IntentBucket  buckets[kRowCount];
    uint32_t                 said[kLogKinds]  = {};
    uint32_t                 total[kLogKinds] = {};
    uint64_t                 denyAtMs = 0;   // when the asker last heard the deny sound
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
bool BlastSpentOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::shots_blast_spent_off);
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
    coop::shots::detail::NoteRefusal(why);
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
// MTA CBulletsyncPacket.cpp:48-66 refuses a trajectory shorter than its minimum. A trace this short has no direction to hold
// against the aim (kMinConeCm), and a creature struck at the muzzle makes one, so it passes here instead.
bool WithinCone(const Row& row, const float dir[3], const float to[3]) {
    const float len = Length3(to);
    if (len <= kMinConeCm) return true;
    const float cosCone = std::cos(row.coneDeg * kDegToRad);
    return Dot3(dir, to) / (Length3(dir) * len) >= cosCone;
}

// Whether the point `p` lies in front of the puppet's aim from its eye, by the melee judge's own bound and test
// (hit_judge::kFacingCosine, FacingCosine). Written so that a NaN fails.
bool Facing(const Look& look, const float p[3]) {
    const FVector at{p[0], p[1], p[2]};
    return coop::hit_judge::FacingCosine(look.aim, look.eye, at) >= coop::hit_judge::kFacingCosine;
}

// Whether the shot's aim `dir`, taken from its origin, lies in front of the puppet's newest streamed aim by the same bound
// and test as Facing (the point a metre along `dir` is the one asked). A NaN fails.
bool FacingAlong(const Look& look, const float origin[3], const float dir[3]) {
    constexpr float kProbeCm = 100.0f;   // the length of a hosted report's end hint (shot_fire_body.cpp EndOf)
    const FVector   from{origin[0], origin[1], origin[2]};
    const FVector   to{origin[0] + dir[0] * kProbeCm, origin[1] + dir[1] * kProbeCm, origin[2] + dir[2] * kProbeCm};
    return coop::hit_judge::FacingCosine(look.aim, from, to) >= coop::hit_judge::kFacingCosine;
}

// A bucket of the row's burst, refilled at its pace: a report spends one token of it, and so does each ShotHit.
coop::net::IntentBudget BudgetOf(const Row& row) {
    return coop::net::IntentBudget{static_cast<float>(row.burst), row.RefillPerS()};
}

// ---- a report ----------------------------------------------------------------------------------------------------

// The reason a report is refused, or null when it passes. `wait` is set, with null returned, when the gun the hand lane
// still owes is the only thing missing. `car` is the row's car when the slot sits in it.
// The order is the cost's: the two checks that read the slot's own ring (a duplicate, the sticky cap), then the rate token,
// then every check that asks the hand history or the engine. Once the bucket is empty a flood of reports costs the host one
// O(1) refusal each. A report that waits for the hand gives its token back: it ran nothing and is served again.
const char* CheckReport(uint8_t slot, SlotState& st, const Row& row, const Item& it, uint64_t now, bool& wait,
                        void*& car) {
    if (st.ring.Find(it.seq)) return "duplicate shot";

    // A shot that lives until its blast (the sticky bomb) is kept open until the blast spends it, so the open ones are bounded.
    if (row.entryLifeMs == kUntilBlast && st.ring.OpenUntilBlast() >= ring::kUntilBlastLiveCap) return "sticky cap";

    coop::net::IntentBucket& bucket = st.buckets[RowIndex(row)];
    if (!bucket.Take(BudgetOf(row), now)) return "rate";

    const char* why = nullptr;
    if (!coop::hit_judge::SlotAlive(slot, why)) return why;
    // MTA CBulletsyncPacket.cpp:193-201 refuses a shot whose weapon the server's copy of the player lacks or has no ammo
    // for. No client's magazine is held here and a gun's ammo is the shooter's own game, so the holder and the row's rate
    // bucket stand in for it.
    if (!HolderOff()) {
        if (row.seat) {
            // The witch car has no hand: the slot must sit in a car of exactly the row's class.
            car = coop::atv_sync::ActorSeatedBy(slot);
            if (!car || ::_wcsicmp(R::ClassNameOf(car).c_str(), row.heldClass) != 0) return "not seated";
        } else if (!GunHeld(slot, row, it.recvMs)) {
            if (coop::hand_item::HandStateOwed(slot)) {
                wait = true;
                bucket.Refund(BudgetOf(row));
                ++coop::shots::detail::MutCounters().waited;
                return nullptr;
            }
            return "gun not held";
        }
    }
    if (row.fungunRule && !ue_wrap::game_mode::FungunHoldAllowed()) return "fungun rule";

    // The origin lies within the row's reach of the shooter, or of its car, widened by the speed it moves in a round trip.
    FVector anchor{};
    if (car ? !E::TryGetActorLocation(car, anchor) : !PuppetLocation(slot, anchor)) return "no puppet";
    const float speed = car ? PL::kMaxCarSpeedCmS : PL::kMaxPlayerSpeedCmS;
    if (!(PL::Dist(anchor, it.origin) <= PL::Slack(speed, RttMs(slot), row.reachCm))) return "origin out of reach";

    // A launcher's end is a direction hint, its flight the blast's to judge; a trace's and a bolt's end lies within the
    // row's range, a direction of the legal length being as long as the boundary lets one be.
    // MTA CGame.cpp:2550-2556 compares rangeSq*1.1 (about 5% of the range, for float tolerance); ours allows the 2% of the
    // direction's legal length (kDirMaxLen), the row's range being the gun Blueprint's own number and not a stat that varies
    // with a skill.
    // A hosted row's end is a direction hint along its aim: the host makes the shot from the origin and the aim.
    if (row.kind != Kind::Launcher && row.kind != Kind::Hosted) {
        const float to[3] = {it.end[0] - it.origin[0], it.end[1] - it.origin[1], it.end[2] - it.origin[2]};
        if (!(Length3(to) <= row.rangeCm * kDirMaxLen)) return "end out of range";
        if (row.kind == Kind::Hitscan && !WithinCone(row, it.dir, to)) return "end off the aim";
    }
    // A trace is made along the aim the shooter's puppet streamed: its end must lie in front of that aim from its eye.
    if (row.kind == Kind::Hitscan) {
        if (!it.look.have) return "no eye";
        if (!Facing(it.look, it.end)) return "not facing";
    }
    // A hosted shot is made by the host from the claimed origin along the claimed dir, so both are held to the puppet: dir
    // lies in front of the streamed aim by the judge's own Facing bound, measured from the ORIGIN (the report's end is only
    // a hint built from dir, so a test from the eye would be satisfied by construction), and the origin is seen from the
    // eye over WorldStatic, so no shot is made from behind a wall. Every hosted row, a dissolve row's included. coneDeg and
    // rangeCm stay 0 for the rows: Facing is the one aim bound.
    if (row.kind == Kind::Hosted) {
        if (!it.look.have) return "no eye";
        if (!FacingAlong(it.look, it.origin, it.dir)) return "not facing";
        const char* sight = nullptr;
        const FVector origin{it.origin[0], it.origin[1], it.origin[2]};
        if (!coop::hit_judge::StaticSight(slot, it.look.eye, origin, sight)) return sight;
    }
    return nullptr;
}

// ---- an entry ----------------------------------------------------------------------------------------------------

// The reason entry `e` of the shot `sh` is refused, or null when it passes, with the target it names.
const char* CheckEntry(uint8_t slot, const Row& row, const ring::Entry& sh, const coop::net::ShotHitEntry& e,
                       uint64_t recvMs, const Look& look, void*& target, bool& isCreature) {
    if (sh.status == ring::Status::Refused && !RefusedKeyOff()) return "shot refused";
    if (ring::Expired(sh, recvMs)) return "shot expired";
    if (row.kind == Kind::Launcher) return "row carries no hits";
    if (!HitsLeftOff() && sh.hitsLeft < e.count) return "hits over the shot";

    target     = coop::hit_target_creature::HostTarget(e.targetEid);
    isCreature = target != nullptr;
    if (!target) target = coop::hit_target_prop::HostTarget(e.targetEid);
    if (!target) return "not a hit target";

    // The host judges each hit, where MTA's server (CBulletsyncPacket.cpp:156-210) bounds the shooter and judges no damage:
    // creatures and props are host-owned elements a client cannot write. The target's place is read as it is now, with no
    // lag compensation and a radius for the body; Source rewinds players only (player_lagcompensation.cpp:345).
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
        if (!look.have) return "no eye";
        if (!Facing(look, e.hitLoc)) return "hit not facing";
        const FVector origin{sh.origin[0], sh.origin[1], sh.origin[2]};
        if (!coop::hit_judge::LineOfSight(slot, origin, hitLoc, target, why)) return why;
        return nullptr;
    }
    // A shot actor: the hit lies within what its speed covered since the report, capped at the row's flight, plus a round
    // trip and the retransmit slack, as the rocket judge's reach is, and never beyond the row's whole range. A bolt arcs,
    // so there is no sight to hold it to, and it ricochets off a surface (the crossbowBolt's ricochet path), so its hit
    // may lie off the aim: no cone is held either.
    uint64_t elapsedMs = recvMs > sh.judgedAtMs ? recvMs - sh.judgedAtMs : 0;
    if (elapsedMs > row.maxFlightMs) elapsedMs = row.maxFlightMs;
    float reach = PL::Slack(row.speedCmS, RttMs(slot), kFlightReachSlackCm) +
                  row.speedCmS * (static_cast<float>(elapsedMs) + PL::kRetransmitSlackMs) / 1000.0f;
    const float most = row.rangeCm * kDirMaxLen + kFlightReachSlackCm;
    if (reach > most) reach = most;
    if (!(Length3(to) <= reach)) return "hit out of flight reach";
    return nullptr;
}

// Whether the entry strikes a prop: its target resolves to a prop (a creature is not one) and its struck point lies
// within a prop's radius of it. The one test every convergence of a prop passes, so a claim naming an element it did not
// strike cannot make the host drive that element.
bool PropStruck(uint8_t slot, const coop::net::ShotHitEntry& e) {
    if (coop::hit_target_creature::HostTarget(e.targetEid)) return false;
    void* prop = coop::hit_target_prop::HostTarget(e.targetEid);
    if (!prop) return false;
    const FVector hitLoc{e.hitLoc[0], e.hitLoc[1], e.hitLoc[2]};
    const char*   why = nullptr;
    return coop::hit_judge::TargetNear(slot, prop, hitLoc, coop::hit_target_prop::kPropTargetRadiusCm, why);
}

// A hit at a prop ran on the shooter's copy (it carries the swing it minted): the host's own pose converges it. Asked of
// an entry whose shot is in the ring only.
void ConvergeProp(uint8_t slot, const coop::net::ShotHitEntry& e) {
    if (PropStruck(slot, e)) coop::hit_target_prop::OnRefused(e.targetEid);
}

// `shotKnown`: the entry's shot is in the ring, so a prop it struck is converged.
void RefuseEntry(uint8_t slot, SlotState& st, uint16_t seq, const coop::net::ShotHitEntry& e, const char* why,
                 bool shotKnown) {
    if (shotKnown) ConvergeProp(slot, e);
    coop::shots::detail::NoteEntryRefusal(why);
    if (Allow(st, kEntryRefused))
        UE_LOGI("shots: entry refused slot=%u seq=%u reason=%s", static_cast<unsigned>(slot),
                static_cast<unsigned>(seq), why);
}

// Every entry of a message refused for one reason; each takes one of the shot's attempts, as a judged entry does.
void RefuseHits(uint8_t slot, SlotState& st, ring::Entry* sh, uint16_t seq, const coop::net::ShotHitEntry* hits,
                uint8_t n, const char* why) {
    for (uint8_t i = 0; i < n; ++i) {
        if (sh && sh->attemptsLeft > 0) --sh->attemptsLeft;
        RefuseEntry(slot, st, seq, hits[i], why, sh != nullptr);
    }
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
            if (!coop::hit_target_creature::HostApply(e.targetEid, p, slot)) break;
            ++done;
            if (!coop::hit_target_creature::HostTarget(e.targetEid)) break;   // it died: no more calls
        }
        if (done == 0) return RefuseEntry(slot, st, sh.seq, e, "addDamage did not run", true);
    } else {
        const char* why = nullptr;
        if (!coop::hit_target_prop::HostApply(e.targetEid, slot, p, why))
            return RefuseEntry(slot, st, sh.seq, e, why, true);
        done = e.count;
    }
    ++coop::shots::detail::MutCounters().entriesApplied;
    if (Allow(st, kApplied))
        UE_LOGI("shots: entry applied slot=%u seq=%u target=%u count=%u damage=%.1f", static_cast<unsigned>(slot),
                static_cast<unsigned>(sh.seq), static_cast<unsigned>(e.targetEid), static_cast<unsigned>(done),
                static_cast<double>(perHit * static_cast<float>(done)));
}

// Each entry takes one of the shot's attempts, whatever its verdict: a shot that has spent them judges no more.
void ApplyEntries(uint8_t slot, SlotState& st, const Row& row, ring::Entry& sh, const coop::net::ShotHitEntry* hits,
                  uint8_t n, uint64_t recvMs, const Look& look) {
    for (uint8_t i = 0; i < n; ++i) {
        if (sh.attemptsLeft == 0) {
            RefuseEntry(slot, st, sh.seq, hits[i], "attempts spent", true);
            continue;
        }
        --sh.attemptsLeft;
        void* target     = nullptr;
        bool  isCreature = false;
        if (const char* why = CheckEntry(slot, row, sh, hits[i], recvMs, look, target, isCreature))
            RefuseEntry(slot, st, sh.seq, hits[i], why, true);
        else
            ApplyEntry(slot, st, row, sh, hits[i], isCreature);
    }
}

// ---- the queue ---------------------------------------------------------------------------------------------------

// The shot into the slot's ring, counting the entry the cap pushed out.
ring::Entry& AddToRing(SlotState& st, const ring::Entry& e, uint64_t now) {
    if (st.ring.Full()) ++coop::shots::detail::MutCounters().ringEvicted;
    return st.ring.Add(e, now);
}

void RememberRpgViewers(ring::Entry& e) {
    if (e.row != kRpgRow) return;
    e.cueMask.ForEach([&](int slot) { e.rpgViewerWorld[slot] = rpg::ViewerWorld(slot); });
}

// MTA has a bullet packet and a projectile packet (CGame.cpp:2953-3016); one report serves every gun kind here, since the
// holder, the rate and the reach judge is the same for both.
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
    e.seq          = it.seq;
    e.row          = it.row;
    e.hitsLeft     = row->hitsPerShot;
    e.attemptsLeft = static_cast<uint8_t>(2 * row->hitsPerShot);   // twice the hits a shot may count, for the retried
    e.judgedAtMs   = it.recvMs;
    for (int i = 0; i < 3; ++i) {
        e.origin[i] = it.origin[i];
        e.dir[i]    = it.dir[i];
        e.end[i]    = it.end[i];
    }
    // A hosted shot passed the report's checks: the host makes it now, inside the asker's feedback scope, and a shot it
    // could not make is refused for that reason.
    if (!why && row->kind == Kind::Hosted) {
        coop::requester_feedback::Scope scope(slot, it.seq);
        why = hosted::Make(slot, it.seq, *row, it.origin, it.dir);
    }
    if (why) {
        // A hosted shot's asker could not foresee the refusal: the game's deny sound plays for it alone.
        if (row->kind == Kind::Hosted && s && now - st.denyAtMs >= kDenyEveryMs) {
            st.denyAtMs = now;
            coop::requester_feedback::Deny(*s, slot);
        }
        // A refused shot is kept, so a hit that names it is refused as that shot's; a seq already in the ring is not
        // overwritten. The report's entries are not judged, but a prop they strike is converged to the host's own pose.
        if (!st.ring.Find(it.seq)) {
            e.status = ring::Status::Refused;
            AddToRing(st, e, now);
        }
        SayRefused(slot, st, it.seq, why);
        for (uint8_t i = 0; i < it.nHits; ++i) ConvergeProp(slot, it.hits[i]);
        return Served::Done;
    }
    ring::Entry& sh = AddToRing(st, e, now);
    LaneCounters& lane = coop::shots::detail::MutCounters();
    ++lane.judged;
    if (it.row < kRowIdSpace) ++lane.judgedBy[it.row];
    if (Allow(st, kJudged))
        UE_LOGI("shots: judged slot=%u seq=%u row=%u", static_cast<unsigned>(slot), static_cast<unsigned>(it.seq),
                static_cast<unsigned>(it.row));
    ApplyEntries(slot, st, *row, sh, it.hits, it.nHits, it.recvMs, it.look);
    // The watchers see the shot the host judged, after its hits are applied; the ring keeps who was told. The cue goes
    // although entries were refused: MTA drops a packet whose damage data is malformed (CBulletsyncPacket.cpp:104-154),
    // but the shot itself passed the report's checks, and each hit has its own verdict.
    sh.cueMask = coop::shots::cue::SendJudged(slot, *row, it.seq, false, it.origin, it.dir, it.end);
    RememberRpgViewers(sh);
    return Served::Done;
}

// A ShotHit: the slot is still a live, world-ready client's; the shot is in the ring; the shot's row has a token for the
// message. Any of these failing refuses every entry of it.
Served ServeHit(uint8_t slot, SlotState& st, const Item& it) {
    ring::Entry* sh  = st.ring.Find(it.seq);
    const Row*   row = sh ? FindRow(sh->row) : nullptr;
    const char*  why = nullptr;
    coop::net::Session* s = SessionPtr();
    if (!s || !s->IsSlotWorldReady(slot))
        why = "slot not world-ready";
    else
        coop::hit_judge::SlotAlive(slot, why);   // null when the puppet lives, else the judge's reason
    // Evicted, or never reported: nothing to judge the hits against.
    if (!why && (!sh || !row)) why = "unknown shot";
    // No bucket token here: the report already paid one for the shot, and its attemptsLeft (2 x hitsPerShot)
    // bounds every follow-up entry, so the shot's messages are bounded with it. A token per ShotHit starved an
    // honest crossbow (its hit always arrives as a ShotHit) after about eight hitting shots.
    if (why) {
        RefuseHits(slot, st, row ? sh : nullptr, it.seq, it.hits, it.nHits, why);
        return Served::Done;
    }
    ApplyEntries(slot, st, *row, *sh, it.hits, it.nHits, it.recvMs, it.look);
    return Served::Done;
}

// A RETIRE: the shot's sticky bomb died without a blast, so the shot no longer counts toward the slot's open ones. A shot
// the ring does not hold, or whose blast already happened, has nothing to retire: counted and said, no more.
Served ServeRetire(uint8_t slot, SlotState& st, const Item& it) {
    LaneCounters& lane = coop::shots::detail::MutCounters();
    ring::Entry*  sh   = st.ring.Find(it.seq);
    if (!sh || sh->blastSpent) {
        ++lane.retireNoop;
        if (Allow(st, kRetired))
            UE_LOGI("shots: retire of no open shot slot=%u seq=%u", static_cast<unsigned>(slot),
                    static_cast<unsigned>(it.seq));
        return Served::Done;
    }
    sh->blastSpent = true;
    if (sh->row == kRpgRow && sh->status == ring::Status::Judged) cue::SendSpent(slot, it.seq);
    ++lane.retired;
    if (Allow(st, kRetired))
        UE_LOGI("shots: retired slot=%u seq=%u", static_cast<unsigned>(slot), static_cast<unsigned>(it.seq));
    return Served::Done;
}

// A message reaches the queue only from a client slot that is world-ready, and only while the queue has room. The
// puppet's eye and aim are read when it does, after the queue's room is known, so a flood pays no read.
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
    // Only a puppet that has had its first pose has an eye: before it, it stands at its spawn point. The aim is the newest
    // the stream carried, not the interpolated one, which trails it.
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(slotIn);
    it.look.have = rp.valid() && rp.HasPose() && rp.TryGetEyePosition(it.look.eye);
    if (it.look.have) it.look.aim = rp.GetLatestAimDirection();
    it.recvMs = coop::net::NowMs();
    st.queue.push_back(std::move(it));
    return true;
}

void Summarize(const char* when) {
    for (int slot = 1; slot < coop::roster_ledger::kMaxSlots; ++slot) {
        const SlotState& st = g_slots[slot];
        if (!st.total[kJudged] && !st.total[kRefused] && !st.total[kApplied] && !st.total[kEntryRefused]) continue;
        UE_LOGI("shots: judge %s slot=%d judged=%u refused=%u entries_applied=%u entries_refused=%u rpg_envelope=%u", when, slot,
                static_cast<unsigned>(st.total[kJudged]), static_cast<unsigned>(st.total[kRefused]),
                static_cast<unsigned>(st.total[kApplied]), static_cast<unsigned>(st.total[kEntryRefused]),
                static_cast<unsigned>(st.total[kRpgEnvelope]));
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
    it.seq    = p.shotSeq;
    it.retire = (p.flags & coop::net::kShotHitRetire) != 0;
    it.nHits  = p.nHits;
    for (uint8_t i = 0; i < p.nHits; ++i) it.hits[i] = p.hits[i];
    Enqueue(slot, std::move(it));
}

Found FindJudged(uint8_t slot, uint16_t seq, uint64_t nowMs, JudgedShot& out) {
    if (slot < 1 || slot >= coop::roster_ledger::kMaxSlots) return Found::Absent;
    SlotState& st = g_slots[slot];
    // A report with the number still queued is not judged yet: the blast that names it waits (at most the 64 queued).
    for (const Item& it : st.queue)
        if (it.isReport && it.seq == seq) {
            ++coop::shots::detail::MutCounters().waitedOnShot;
            return Found::Pending;
        }
    const ring::Entry* e = st.ring.Find(seq);
    if (!e || ring::Expired(*e, nowMs)) return Found::Absent;
    if (e->status == ring::Status::Refused) return Found::Refused;
    if (e->blastSpent && !BlastSpentOff()) return Found::Spent;
    out.row        = FindRow(e->row);
    out.judgedAtMs = e->judgedAtMs;
    for (int i = 0; i < 3; ++i) out.origin[i] = e->origin[i];
    return out.row ? Found::Judged : Found::Absent;
}

namespace {
bool PrepareRpgPoseForSlot(SlotState& state, uint8_t shooter, uint32_t sample, const net::RpgRocketPose& rocket,
                           uint64_t nowMs, players::SlotMask viewers) {
    ring::Entry* e = state.ring.Find(rocket.shotSeq);
    if (!e || e->row != kRpgRow || e->status != ring::Status::Judged || e->blastSpent || ring::Expired(*e, nowMs))
        return false;
    if (shooter != 0) {
        const float elapsed = static_cast<float>(nowMs - e->judgedAtMs) + RttMs(shooter) + PL::kRetransmitSlackMs;
        const float reach = FindRow(kRpgRow)->speedCmS * elapsed / 1000.f + kFlightReachSlackCm;
        if (!(PL::Dist(FVector{rocket.pos[0], rocket.pos[1], rocket.pos[2]}, e->origin) <= reach) &&
            !dev::rpg_hardening_drill::Red(dev::rpg_hardening_drill::Fault::Envelope)) {
            if (!e->rpgEnvelopeNoted) {
                e->rpgEnvelopeNoted = true;
                ++detail::MutCounters().rpgEnvelopeRefused;
                if (Allow(state, kRpgEnvelope))
                    UE_LOGI("shots: RPG pose outside its flight envelope slot=%u seq=%u", unsigned(shooter), unsigned(e->seq));
            }
            return false;
        }
    }
    viewers.ForEach([&](int viewer) {
        const uint32_t world = rpg::ViewerWorld(viewer);
        if (!world || e->rpgViewerWorld[viewer] == world) return;
        if (!cue::SendRpgReplay(shooter, viewer, sample, rocket, e->dir)) return;
        e->rpgViewerWorld[viewer] = world;
        e->cueMask.Set(viewer);
    });
    return true;
}
}  // namespace

bool PrepareRpgPose(uint8_t shooter, uint32_t sample, const net::RpgRocketPose& rocket, uint64_t nowMs,
                    players::SlotMask viewers) {
    return PrepareRpgPoseForSlot(g_slots[shooter], shooter, sample, rocket, nowMs, viewers);
}

dev::rpg_hardening_drill::Verdict CheckRpgEnvelopeForDrill() {
    using dev::rpg_hardening_drill::Verdict;
    SlotState state;
    ring::Entry entry{};
    entry.seq = 1;
    entry.row = kRpgRow;
    entry.judgedAtMs = net::NowMs();
    state.ring.Add(entry, entry.judgedAtMs);
    net::RpgRocketPose pose{entry.seq, {1000000.f, 0.f, 0.f}, {}};
    auto& refused = detail::MutCounters().rpgEnvelopeRefused;
    const auto before = refused;
    const bool first = PrepareRpgPoseForSlot(state, 1, 1, pose, entry.judgedAtMs, {});
    const bool repeated = PrepareRpgPoseForSlot(state, 1, 2, pose, entry.judgedAtMs, {});
    pose.pos[0] = 100.f;
    const bool recovered = PrepareRpgPoseForSlot(state, 1, 3, pose, entry.judgedAtMs, {});
    const auto counted = refused - before;
    refused = before;
    UE_LOGI("[RPG-HARDENING] envelope accepted=%d repeated=%d count=%llu recovered=%d", first, repeated,
            static_cast<unsigned long long>(counted), recovered);
    return !first && !repeated && counted == 1 && recovered ? Verdict::Pass : Verdict::Fail;
}

void SpendBlast(uint8_t slot, uint16_t seq) {
    if (slot >= coop::roster_ledger::kMaxSlots) return;
    if (ring::Entry* e = g_slots[slot].ring.Find(seq)) e->blastSpent = true;
}

void NoteOwnCue(const Row& row, uint16_t seq, const float origin[3], const float dir[3], const float end[3],
                coop::players::SlotMask mask) {
    ring::Ring& r = g_slots[0].ring;
    ring::Entry* e = r.Find(seq);
    if (!e) {
        const uint64_t now = coop::net::NowMs();
        e = &AddToRing(g_slots[0], ring::Entry{}, now);
    }
    e->seq        = seq;
    e->row        = row.id;
    e->status     = ring::Status::Judged;
    e->judgedAtMs = coop::net::NowMs();
    for (int i = 0; i < 3; ++i) {
        e->origin[i] = origin[i];
        e->dir[i]    = dir[i];
        e->end[i]    = end[i];
    }
    e->cueMask = mask;
    RememberRpgViewers(*e);
}

bool TakeCue(uint8_t slot, uint16_t seq, CueRecord& out) {
    if (slot >= coop::roster_ledger::kMaxSlots) return false;
    ring::Entry* e = g_slots[slot].ring.Find(seq);
    if (!e || e->cueMask.None()) return false;
    out.row = FindRow(e->row);
    for (int i = 0; i < 3; ++i) {
        out.origin[i] = e->origin[i];
        out.dir[i]    = e->dir[i];
        out.end[i]    = e->end[i];
    }
    out.mask = e->cueMask;
    e->cueMask.ClearAll();
    return out.row != nullptr;
}

void Tick() {
    coop::net::Session* s = SessionPtr();
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    for (int slot = 1; slot < coop::roster_ledger::kMaxSlots; ++slot) {
        SlotState& st = g_slots[slot];
        for (int n = 0; n < kServePerTick && !st.queue.empty(); ++n) {
            // Served in place: a push behind it leaves the front where it is, and only this loop pops.
            const Item& it = st.queue.front();
            const auto id = static_cast<uint8_t>(slot);
            const Served r = it.isReport ? ServeReport(id, st, it) : it.retire ? ServeRetire(id, st, it) : ServeHit(id, st, it);
            if (r == Served::Wait) break;
            st.queue.pop_front();
        }
    }
    // The rings count the entries whose life has passed on a thirtieth tick: a count nothing waits on.
    if (++g_expiryTick < kExpiryEveryTicks) return;
    g_expiryTick = 0;
    const uint64_t now = coop::net::NowMs();
    for (int slot = 1; slot < coop::roster_ledger::kMaxSlots; ++slot) {
        SlotState& st = g_slots[slot];
        if (st.ring.Size() == 0) continue;
        coop::shots::detail::MutCounters().ringExpired += st.ring.TakeExpired(now);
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
